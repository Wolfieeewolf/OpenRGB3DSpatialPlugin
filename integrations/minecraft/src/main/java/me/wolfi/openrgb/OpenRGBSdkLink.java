// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb;

import java.io.BufferedOutputStream;
import java.io.DataInputStream;
import java.io.EOFException;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.ConcurrentLinkedQueue;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import java.util.concurrent.locks.LockSupport;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * The mod's link to the OpenRGB 3D Spatial plugin: an OpenRGB SDK client (OpenRGB's own network
 * protocol, default 127.0.0.1:6742) sending plugin-specific packets that OpenRGB hands to the plugin.
 *
 * <p>Nothing here runs on the game's threads: callers drop data into a mailbox and return. A sender
 * thread connects, does the SDK handshake, finds the plugin in OpenRGB's plugin list and writes;
 * a reader thread takes OpenRGB's replies (and skips packets it does not need).
 */
final class OpenRGBSdkLink
{
    private static final Logger LOGGER = LoggerFactory.getLogger("openrgb-sender");

    /* OpenRGB SDK (NetworkProtocol.h). */
    private static final int HEADER_BYTES = 16;
    private static final int SDK_PROTOCOL_VERSION = 6;
    private static final int PKT_REQUEST_PROTOCOL_VERSION = 40;
    private static final int PKT_SET_CLIENT_NAME = 50;
    private static final int PKT_GET_PLUGIN_LIST = 200;
    private static final int PKT_PLUGIN_SPECIFIC = 201;
    private static final int MAX_PACKET_BYTES = 8 * 1024 * 1024;

    /* The plugin's packets (engines/game/Game/RoomSampleFrameProtocol.h, kSdk*). */
    static final String PLUGIN_NAME = "OpenRGB 3D Spatial LED Control";
    private static final int PLUGIN_TELEMETRY_JSON = 1;
    private static final int PLUGIN_ROOM_FRAME = 2;
    private static final int PLUGIN_GET_ROOM_CONFIG = 3;
    private static final int CONFIG_OFF = 0;
    private static final int CONFIG_UNCHANGED = 1;
    private static final int CONFIG_FOLLOWS = 2;

    private static final long CONFIG_POLL_NS = 50_000_000L;   /* ask for the room config 20 times a second */
    private static final long RETRY_NS = 2_000_000_000L;      /* reconnect / look for the plugin again */
    private static final int TELEMETRY_QUEUE_MAX = 64;

    enum State
    {
        OFF,            /* not wanted (no world, or switched off) */
        NO_SERVER,      /* OpenRGB's SDK server is not reachable */
        NO_PLUGIN,      /* connected, but the plugin is not in OpenRGB's plugin list */
        CONNECTED
    }

    private volatile State state = State.OFF;
    private volatile boolean wanted;
    private volatile boolean roomWanted;
    private volatile String host = "127.0.0.1";
    private volatile int port = 6742;
    private volatile boolean reconnect;

    private final ConcurrentLinkedQueue<byte[]> telemetry = new ConcurrentLinkedQueue<>();
    private final AtomicInteger telemetryCount = new AtomicInteger();
    /** Newest room frame not yet sent, and a spare buffer to fill the next one into. */
    private final AtomicReference<byte[]> pendingFrame = new AtomicReference<>();
    private final AtomicReference<byte[]> spareFrame = new AtomicReference<>();
    private volatile RoomSampleConfigReader.Config config;

    private Thread sender;

    /* Sender-thread state. */
    private Socket socket;
    private OutputStream out;
    private Thread reader;
    private volatile int pluginIndex = -1;
    private volatile boolean pluginListAnswered;
    private volatile boolean configAnswered = true;
    private volatile int knownConfigId;
    private boolean loggedNoPlugin;
    private long lastConfigAskNs;
    private long lastNoServerLogMs;
    private final byte[] header = new byte[HEADER_BYTES + 4];
    private final ByteBuffer headerBuf = ByteBuffer.wrap(header).order(ByteOrder.LITTLE_ENDIAN);

    State state()
    {
        return state;
    }

    /** The plugin's newest room config (null = Room Ambilight off or not linked). */
    RoomSampleConfigReader.Config config()
    {
        return config;
    }

    /** Main thread: link only while in a world with sending on. */
    void setWanted(boolean wantedNow, boolean roomNow, String hostNow, int portNow)
    {
        if(!hostNow.equals(host) || portNow != port)
        {
            host = hostNow;
            port = portNow;
            reconnect = true;
        }
        roomWanted = roomNow;
        if(wantedNow == wanted)
        {
            return;
        }
        wanted = wantedNow;
        if(wantedNow && (sender == null || !sender.isAlive()))
        {
            sender = new Thread(this::senderLoop, "OpenRGB SDK link");
            sender.setDaemon(true);
            sender.start();
        }
        LockSupport.unpark(sender);
    }

    /** Settings changed (host / port): connect again. */
    void settingsChanged()
    {
        reconnect = true;
        LockSupport.unpark(sender);
    }

    /** Any thread: one telemetry event (JSON). Dropped while not linked. */
    void sendTelemetry(String json)
    {
        if(state != State.CONNECTED)
        {
            return;
        }
        if(telemetryCount.incrementAndGet() > TELEMETRY_QUEUE_MAX)
        {
            telemetry.poll(); /* OpenRGB is not keeping up: keep the newest */
            telemetryCount.decrementAndGet();
        }
        telemetry.add(json.getBytes(StandardCharsets.UTF_8));
        LockSupport.unpark(sender);
    }

    /** Render thread: a buffer of exactly {@code bytes} to fill with the next room frame. */
    byte[] frameBuffer(int bytes)
    {
        final byte[] spare = spareFrame.getAndSet(null);
        return spare != null && spare.length == bytes ? spare : new byte[bytes];
    }

    /** Render thread: hand over a filled frame; the newest replaces one not yet sent. False
        while not linked (the frame is not sent). */
    boolean postFrame(byte[] frame)
    {
        if(state != State.CONNECTED)
        {
            spareFrame.set(frame);
            return false;
        }
        final byte[] dropped = pendingFrame.getAndSet(frame);
        if(dropped != null)
        {
            spareFrame.set(dropped);
        }
        LockSupport.unpark(sender);
        return true;
    }

    private void senderLoop()
    {
        long nextTryNs = 0L;
        while(true)
        {
            if(!wanted)
            {
                disconnect(State.OFF);
                LockSupport.parkNanos(RETRY_NS);
                if(!wanted)
                {
                    continue;
                }
            }
            if(reconnect)
            {
                reconnect = false;
                disconnect(State.OFF);
                nextTryNs = 0L;
            }
            try
            {
                final long now = System.nanoTime();
                if(socket != null && socket.isClosed())
                {
                    throw new IOException("closed by OpenRGB");
                }
                if(socket == null)
                {
                    if(now - nextTryNs < 0)
                    {
                        LockSupport.parkNanos(Math.min(RETRY_NS, nextTryNs - now));
                        continue;
                    }
                    nextTryNs = now + RETRY_NS;
                    connect();
                    continue;
                }
                if(pluginIndex < 0)
                {
                    if(pluginListAnswered && now - nextTryNs >= 0)
                    {
                        pluginListAnswered = false;
                        nextTryNs = now + RETRY_NS;
                        writePacket(0, PKT_GET_PLUGIN_LIST, -1, null, 0, 0);
                        out.flush();
                    }
                    LockSupport.parkNanos(50_000_000L);
                    continue;
                }
                sendPending(now);
                LockSupport.parkNanos(CONFIG_POLL_NS);
            }
            catch(IOException e)
            {
                QuietCatch.debug(LOGGER, "OpenRGB SDK link lost", e);
                if(state == State.CONNECTED)
                {
                    LOGGER.info("OpenRGB SDK link closed: {}", e.toString());
                }
                disconnect(State.NO_SERVER);
            }
        }
    }

    private void connect()
    {
        final String h = host;
        final int p = port;
        final Socket s = new Socket();
        try
        {
            s.setTcpNoDelay(true);
            s.connect(new InetSocketAddress(h, p), 1000);
            socket = s;
            out = new BufferedOutputStream(s.getOutputStream(), 64 * 1024);
            pluginIndex = -1;
            pluginListAnswered = false;
            configAnswered = true;
            knownConfigId = 0;
            loggedNoPlugin = false;
            state = State.NO_PLUGIN;
            reader = new Thread(() -> readerLoop(s), "OpenRGB SDK link reader");
            reader.setDaemon(true);
            reader.start();

            /* OpenRGB SDK handshake: protocol version, client name, then the plugin list. */
            final byte[] version = new byte[4];
            ByteBuffer.wrap(version).order(ByteOrder.LITTLE_ENDIAN).putInt(SDK_PROTOCOL_VERSION);
            writePacket(0, PKT_REQUEST_PROTOCOL_VERSION, -1, version, 0, 4);
            final byte[] name = "Minecraft (OpenRGB 3D Spatial)\0".getBytes(StandardCharsets.UTF_8);
            writePacket(0, PKT_SET_CLIENT_NAME, -1, name, 0, name.length);
            writePacket(0, PKT_GET_PLUGIN_LIST, -1, null, 0, 0);
            out.flush();
        }
        catch(IOException e)
        {
            try
            {
                s.close();
            }
            catch(IOException ignored)
            {
                /* already closed */
            }
            socket = null;
            state = State.NO_SERVER;
            final long nowMs = System.currentTimeMillis();
            if(nowMs - lastNoServerLogMs >= 30_000L)
            {
                lastNoServerLogMs = nowMs;
                LOGGER.info("Can't reach OpenRGB's SDK server at {}:{} (in OpenRGB: SDK Server tab, Start Server)", h, p);
            }
        }
    }

    private void disconnect(State next)
    {
        state = next;
        config = null;
        pluginIndex = -1;
        if(socket != null)
        {
            try
            {
                socket.close(); /* also ends the reader */
            }
            catch(IOException ignored)
            {
                /* already closed */
            }
            socket = null;
            out = null;
        }
        telemetry.clear();
        telemetryCount.set(0);
        final byte[] frame = pendingFrame.getAndSet(null);
        if(frame != null)
        {
            spareFrame.set(frame);
        }
    }

    private void sendPending(long now) throws IOException
    {
        final int index = pluginIndex;
        boolean wrote = false;
        byte[] json;
        while((json = telemetry.poll()) != null)
        {
            telemetryCount.decrementAndGet();
            writePacket(index, PKT_PLUGIN_SPECIFIC, PLUGIN_TELEMETRY_JSON, json, 0, json.length);
            wrote = true;
        }
        final byte[] frame = pendingFrame.getAndSet(null);
        if(frame != null)
        {
            writePacket(index, PKT_PLUGIN_SPECIFIC, PLUGIN_ROOM_FRAME, frame, 0, frame.length);
            spareFrame.compareAndSet(null, frame);
            wrote = true;
        }
        if(!roomWanted)
        {
            config = null;
        }
        else if(configAnswered && now - lastConfigAskNs >= CONFIG_POLL_NS)
        {
            final byte[] known = new byte[4];
            ByteBuffer.wrap(known).order(ByteOrder.LITTLE_ENDIAN).putInt(knownConfigId);
            configAnswered = false;
            lastConfigAskNs = now;
            writePacket(index, PKT_PLUGIN_SPECIFIC, PLUGIN_GET_ROOM_CONFIG, known, 0, 4);
            wrote = true;
        }
        else if(!configAnswered && now - lastConfigAskNs > 2_000_000_000L)
        {
            configAnswered = true; /* no answer in 2 s (older plugin?): ask again */
        }
        if(wrote)
        {
            out.flush();
        }
    }

    /**
     * One OpenRGB SDK packet. {@code pluginPkt} >= 0 adds the plugin packet id in front of the data
     * (PLUGIN_SPECIFIC); the packet device id is then the plugin's index in OpenRGB's plugin list.
     */
    private void writePacket(int devId, int pktId, int pluginPkt, byte[] data, int off, int len) throws IOException
    {
        final int extra = pluginPkt >= 0 ? 4 : 0;
        headerBuf.clear();
        headerBuf.put((byte)'O').put((byte)'R').put((byte)'G').put((byte)'B');
        headerBuf.putInt(devId);
        headerBuf.putInt(pktId);
        headerBuf.putInt(len + extra);
        if(pluginPkt >= 0)
        {
            headerBuf.putInt(pluginPkt);
        }
        out.write(header, 0, HEADER_BYTES + extra);
        if(len > 0)
        {
            out.write(data, off, len);
        }
    }

    private void readerLoop(Socket s)
    {
        try
        {
            final InputStream raw = s.getInputStream();
            final DataInputStream in = new DataInputStream(new java.io.BufferedInputStream(raw, 64 * 1024));
            final byte[] hdr = new byte[HEADER_BYTES];
            final ByteBuffer hb = ByteBuffer.wrap(hdr).order(ByteOrder.LITTLE_ENDIAN);
            byte[] body = new byte[4096];
            while(!s.isClosed())
            {
                in.readFully(hdr);
                if(hdr[0] != 'O' || hdr[1] != 'R' || hdr[2] != 'G' || hdr[3] != 'B')
                {
                    throw new IOException("not an OpenRGB SDK packet");
                }
                final int pktId = hb.getInt(8);
                final int size = hb.getInt(12);
                if(size < 0 || size > MAX_PACKET_BYTES)
                {
                    throw new IOException("OpenRGB SDK packet too large: " + size);
                }
                if(pktId != PKT_GET_PLUGIN_LIST && pktId != PKT_PLUGIN_SPECIFIC)
                {
                    skipFully(in, size); /* protocol version, server name, device list changes, ... */
                    continue;
                }
                if(body.length < size)
                {
                    body = new byte[size];
                }
                in.readFully(body, 0, size);
                if(pktId == PKT_GET_PLUGIN_LIST)
                {
                    onPluginList(ByteBuffer.wrap(body, 0, size).order(ByteOrder.LITTLE_ENDIAN));
                }
                else if(size >= 8)
                {
                    final ByteBuffer b = ByteBuffer.wrap(body, 0, size).order(ByteOrder.LITTLE_ENDIAN);
                    if(b.getInt() == PLUGIN_GET_ROOM_CONFIG)
                    {
                        onConfig(b.getInt(), body, 8, size - 8);
                    }
                }
            }
        }
        catch(IOException e)
        {
            QuietCatch.debug(LOGGER, "OpenRGB SDK reader ended", e);
        }
        try
        {
            s.close(); /* the sender notices on its next write and reconnects */
        }
        catch(IOException ignored)
        {
            /* already closed */
        }
        LockSupport.unpark(sender);
    }

    private static void skipFully(DataInputStream in, int n) throws IOException
    {
        int left = n;
        while(left > 0)
        {
            final int skipped = in.skipBytes(left);
            if(skipped <= 0)
            {
                throw new EOFException();
            }
            left -= skipped;
        }
    }

    /** OpenRGB's plugin list: uint32 size, uint16 count, then per plugin name / description /
        version (uint16 length + text with its 0), uint32 index, uint32 SDK version. */
    private void onPluginList(ByteBuffer b)
    {
        int found = -1;
        try
        {
            b.getInt();
            final int count = b.getShort() & 0xFFFF;
            for(int i = 0; i < count; i++)
            {
                final String name = readString(b);
                readString(b);
                readString(b);
                final int index = b.getInt();
                b.getInt();
                if(PLUGIN_NAME.equals(name))
                {
                    found = index;
                }
            }
        }
        catch(RuntimeException e)
        {
            LOGGER.warn("Could not read OpenRGB's plugin list: {}", e.toString());
        }
        if(found >= 0)
        {
            pluginIndex = found;
            state = State.CONNECTED;
            LOGGER.info("Linked to OpenRGB 3D Spatial through OpenRGB's SDK server ({}:{})", host, port);
        }
        else if(!loggedNoPlugin)
        {
            loggedNoPlugin = true;
            LOGGER.info("OpenRGB is running, but the OpenRGB 3D Spatial plugin is not loaded in it");
        }
        pluginListAnswered = true;
        LockSupport.unpark(sender);
    }

    private static String readString(ByteBuffer b)
    {
        final int len = b.getShort() & 0xFFFF;
        final byte[] text = new byte[len];
        b.get(text);
        final int end = len > 0 && text[len - 1] == 0 ? len - 1 : len;
        return new String(text, 0, end, StandardCharsets.UTF_8);
    }

    private void onConfig(int status, byte[] data, int off, int len)
    {
        if(status == CONFIG_OFF)
        {
            config = null;
            knownConfigId = 0;
        }
        else if(status == CONFIG_FOLLOWS)
        {
            final RoomSampleConfigReader.Config parsed = RoomSampleConfigReader.parse(data, off, len);
            config = parsed;
            knownConfigId = parsed != null ? parsed.configId : 0;
        }
        /* CONFIG_UNCHANGED: keep it */
        configAnswered = true;
    }
}
