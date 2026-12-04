// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb;

import net.fabricmc.api.ClientModInitializer;
import net.fabricmc.fabric.api.client.event.lifecycle.v1.ClientTickEvents;
import net.minecraft.client.Minecraft;
import net.minecraft.client.player.LocalPlayer;
import net.minecraft.world.phys.Vec3;

import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.nio.charset.StandardCharsets;
import java.util.Locale;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * Sends the player's vitals and damage to OpenRGB (UDP) and Room Ambilight colours (shared memory):
 * every LED direction the plugin publishes takes its colour from the six game pictures drawn around
 * the player ({@link SixViewCapture}). Reads the game only; never changes gameplay.
 */
public class OpenRGBSenderMod implements ClientModInitializer
{
    private static final Logger LOGGER = LoggerFactory.getLogger("openrgb-sender");
    private static final long DAMAGE_DIR_MAX_AGE_MS = 450L;
    /** LED colours are published at most this often (one per new picture, frame rate at most). */
    private static final long PUBLISH_INTERVAL_NS = 1_000_000_000L / 240;

    private static OpenRGBSenderMod instance;

    private float lastHealth = -1.0f;
    private int clientTickCounter = 0;

    private static DatagramSocket sharedUdpSocket;
    private static InetAddress sharedUdpAddress;
    private static String cachedHost = null;
    private static int cachedPort = -1;
    private static final Object sharedUdpLock = new Object();

    private final RoomSampleConfigReader roomSampleConfigReader = new RoomSampleConfigReader();
    private final RoomSampleFrameShmWriter roomSampleFrameShmWriter = new RoomSampleFrameShmWriter();
    private int lastLoggedRoomConfigId = Integer.MIN_VALUE;
    private long lastWaitingForConfigLogMs = 0L;

    /** LED colours, RGBA per published LED direction (not a dense cubemap). */
    private byte[] roomSampleRgbaBuffer = new byte[0];
    /** Player-local unit direction per LED (right, up, forward), fixed for a room config. */
    private float[] roomLedDirs = new float[0];
    private int roomLedDirsConfigId = Integer.MIN_VALUE;
    private int[] roomLedFlats = new int[0];
    private RoomSampleConfigReader.Config roomLastCfg;
    private long roomLastPublishNs;
    private long roomFramesSent;
    private final org.joml.Vector4f projScratch = new org.joml.Vector4f();
    private final int[] rgbScratch = new int[3];

    @Override
    public void onInitializeClient()
    {
        instance = this;
        OpenRGBSenderConfig.get();
        ClientTickEvents.END_CLIENT_TICK.register(OpenRGBSenderMod::onClientTick);
        SixViewCapture.onNewFace = this::publishLedColours;
        roomSampleFrameShmWriter.setPublishListener((frameId, timestampMs, configId) ->
        {
            synchronized(sharedUdpLock)
            {
                if(sharedUdpSocket == null || sharedUdpSocket.isClosed() || sharedUdpAddress == null)
                {
                    return;
                }
                try
                {
                    sendRoomSampleShmNotify(sharedUdpSocket, sharedUdpAddress, frameId, timestampMs, configId);
                }
                catch(Exception e)
                {
                    QuietCatch.debug(LOGGER, "room sample shm notify failed", e);
                }
            }
        });
    }

    public static void invalidateUdpTarget()
    {
        synchronized(sharedUdpLock)
        {
            if(sharedUdpSocket != null)
            {
                sharedUdpSocket.close();
                sharedUdpSocket = null;
            }
            sharedUdpAddress = null;
            cachedHost = null;
            cachedPort = -1;
        }
    }

    /** What Room Ambilight is doing right now (Mod Menu screen; main thread). */
    public static final class LiveStats
    {
        public boolean linked;
        public long framesSent;
        public int leds;
        public byte[] ledRgba = new byte[0];
        public boolean picturesOn;
        public int pictureSize;
        public int readSize;
        public int picturesPerSecond;
        public float msPerPicture;
        public float headingDeg;
        /** The front picture (null until the first one is in). */
        SixViewCapture.Picture front;
    }

    public static LiveStats liveStats()
    {
        final LiveStats s = new LiveStats();
        final OpenRGBSenderMod m = instance;
        if(m == null)
        {
            return s;
        }
        s.framesSent = m.roomFramesSent;
        final RoomSampleConfigReader.Config cfg = m.roomLastCfg;
        if(cfg != null)
        {
            s.linked = cfg.isEnabled();
            s.picturesOn = cfg.sixView();
            s.pictureSize = cfg.sixViewSize;
            s.readSize = Math.min(cfg.sixViewSize, cfg.sixViewRead);
            s.headingDeg = cfg.headingDeg;
        }
        s.picturesPerSecond = SixViewCapture.statViewsPerSec;
        s.msPerPicture = SixViewCapture.statViewMsX100 / 100.0f;
        s.front = SixViewCapture.faces[0];
        final int n = m.roomLedFlats.length;
        if(m.roomSampleRgbaBuffer.length == n * 4)
        {
            s.leds = n;
            s.ledRgba = m.roomSampleRgbaBuffer.clone();
        }
        return s;
    }

    /**
     * End of each client tick via {@link net.fabricmc.fabric.api.client.event.lifecycle.v1.ClientTickEvents}
     * (main thread only): read the room config, send vitals.
     */
    public static void onClientTick(Minecraft client)
    {
        if(instance == null || client == null)
        {
            return;
        }
        instance.tickRoomConfig(client);
        instance.tickSendTelemetry(client);
    }

    /** Follow the plugin's room config: the LED directions and how the pictures are drawn. */
    private void tickRoomConfig(Minecraft client)
    {
        final OpenRGBSenderConfig cfg = OpenRGBSenderConfig.get();
        RoomSampleConfigReader.Config roomCfg = null;
        if(client.player != null && client.level != null && cfg.enabled && cfg.sendRoomSampleFrames)
        {
            try
            {
                roomCfg = roomSampleConfigReader.readLatest();
                ensureSharedUdp(cfg);
            }
            catch(Exception e)
            {
                LOGGER.warn("Room Ambilight config read failed: {}", e.toString());
            }
        }
        if(cfg.enabled && cfg.sendRoomSampleFrames && client.player != null)
        {
            logRoomConfigState(roomCfg); /* no "waiting" lines while you have it switched off */
        }
        final boolean on = roomCfg != null && roomCfg.isEnabled() && roomCfg.isCubemap() && roomCfg.hasImportantCells()
                && roomCfg.sixView();
        SixViewCapture.enabled = on;
        if(!on)
        {
            roomLastCfg = roomCfg;
            return;
        }
        SixViewCapture.faceSize = roomCfg.sixViewSize;
        SixViewCapture.readSize = roomCfg.sixViewRead;
        final int[] important = roomCfg.importantFlatIndices;
        if(roomSampleRgbaBuffer.length != important.length * 4)
        {
            roomSampleRgbaBuffer = new byte[important.length * 4];
        }
        ensureLedDirections(roomCfg, important);
        roomLastCfg = roomCfg;
    }

    private void tickSendTelemetry(Minecraft client)
    {
        if(client.player == null || client.level == null)
        {
            return;
        }
        final OpenRGBSenderConfig cfg = OpenRGBSenderConfig.get();
        if(!cfg.enabled)
        {
            return;
        }
        clientTickCounter++;
        if(clientTickCounter % cfg.telemetryTickDivisor != 0)
        {
            return;
        }
        try
        {
            DatagramSocket socket = ensureSharedUdp(cfg);
            InetAddress address = sharedUdpAddress;
            LocalPlayer player = client.player;
            sendPlayerPose(socket, address, player, cfg);
            sendHealthState(socket, address, player);
            sendDamageEventIfNeeded(socket, address, player);
        }
        catch(Exception e)
        {
            LOGGER.warn("Telemetry send failed: {}", e.toString());
        }
    }

    private static DatagramSocket ensureSharedUdp(OpenRGBSenderConfig cfg) throws Exception
    {
        synchronized(sharedUdpLock)
        {
            if(sharedUdpSocket != null && !sharedUdpSocket.isClosed() &&
               cfg.host.equals(cachedHost) && cfg.port == cachedPort && sharedUdpAddress != null)
            {
                return sharedUdpSocket;
            }
            if(sharedUdpSocket != null)
            {
                sharedUdpSocket.close();
            }
            sharedUdpSocket = new DatagramSocket();
            sharedUdpAddress = InetAddress.getByName(cfg.host);
            cachedHost = cfg.host;
            cachedPort = cfg.port;
            return sharedUdpSocket;
        }
    }

    private void sendPlayerPose(DatagramSocket socket, InetAddress address, LocalPlayer player, OpenRGBSenderConfig cfg) throws Exception
    {
        Vec3 look = player.getViewVector(1.0f);
        String json = String.format(Locale.US,
                "{\"version\":1,\"type\":\"player_pose\",\"timestamp_ms\":%d,\"source\":\"minecraft-fabric\",\"x\":%.4f,\"y\":%.4f,\"z\":%.4f,\"fx\":%.5f,\"fy\":%.5f,\"fz\":%.5f,\"ux\":0.0,\"uy\":1.0,\"uz\":0.0,\"blocks_per_m\":%.4f}",
                System.currentTimeMillis(),
                player.getX(), player.getEyeY(), player.getZ(),
                look.x, look.y, look.z,
                cfg.blocksPerMeter);
        sendJson(socket, address, json);
    }

    private void sendHealthState(DatagramSocket socket, InetAddress address, LocalPlayer player) throws Exception
    {
        final int hunger = player.getFoodData().getFoodLevel();
        final int maxHunger = 20;
        final int air = player.getAirSupply();
        final int maxAir = player.getMaxAirSupply();
        final var held = player.getMainHandItem();
        final boolean hasDurability = !held.isEmpty() && held.getMaxDamage() > 0;
        final int durabilityMax = hasDurability ? Math.max(1, held.getMaxDamage()) : 1;
        final int durability = hasDurability ? Math.max(0, durabilityMax - held.getDamageValue()) : 0;
        final float hpPerHeart = 2.0f;
        final float hearts = player.getHealth() / hpPerHeart;
        final float heartsMax = Math.max(0.01f, player.getMaxHealth() / hpPerHeart);
        String json = String.format(Locale.US,
                "{\"version\":1,\"type\":\"health_state\",\"timestamp_ms\":%d,\"source\":\"minecraft-fabric\",\"health\":%.4f,\"health_max\":%.4f,\"hp_per_heart\":%.4f,\"hearts\":%.4f,\"hearts_max\":%.4f,\"hunger\":%d,\"hunger_max\":%d,\"air\":%d,\"air_max\":%d,\"item_durability_valid\":%s,\"item_durability\":%d,\"item_durability_max\":%d}",
                System.currentTimeMillis(),
                player.getHealth(), player.getMaxHealth(),
                hpPerHeart, hearts, heartsMax,
                hunger, maxHunger, air, maxAir,
                hasDurability ? "true" : "false", durability, durabilityMax);
        sendJson(socket, address, json);
    }

    /** Player-local direction per LED from its cubemap texel: fixed for a room config. */
    private void ensureLedDirections(RoomSampleConfigReader.Config cfg, int[] important)
    {
        if(roomLedDirsConfigId == cfg.configId && roomLedFlats == important && roomLedDirs.length == important.length * 3)
        {
            return;
        }
        final int sx = cfg.sizeX;
        final int sy = cfg.sizeY;
        final int sz = RoomSampleCubemap.FACE_COUNT;
        final int n = important.length;
        roomLedDirs = new float[n * 3];
        final float[] dir = new float[3];
        for(int i = 0; i < n; i++)
        {
            final int flat = important[i];
            final int face = flat % sz;
            final int t = flat / sz;
            final int v = t % sy;
            final int u = t / sy;
            RoomSampleCubemap.uvToDirection(face, (u + 0.5f) / (float)sx, (v + 0.5f) / (float)sy, dir);
            roomLedDirs[i * 3] = dir[0];
            roomLedDirs[i * 3 + 1] = dir[1];
            roomLedDirs[i * 3 + 2] = dir[2];
        }
        roomLedFlats = important;
        roomLedDirsConfigId = cfg.configId;
    }

    /**
     * An LED's colour: its direction, turned with the player (left/right only, so the room does not
     * tilt when looking up or down), projected onto the picture that shows it most centrally. Faces
     * drawn a few frames apart can leave a hair-thin gap at their joins: the nearest face is clamped
     * across it, never black.
     */
    private void ledColour(double fx, double fz, byte[] rgba, int i)
    {
        /* right = forward x up */
        final double rx = -fz;
        final double rz = fx;
        final double lr = roomLedDirs[i * 3];
        final double lu = roomLedDirs[i * 3 + 1];
        final double lf = roomLedDirs[i * 3 + 2];
        final float wx = (float)(lr * rx + lf * fx);
        final float wy = (float)lu;
        final float wz = (float)(lr * rz + lf * fz);
        final int o = i * 4;
        SixViewCapture.Picture best = null;
        float bestU = 0.0f;
        float bestV = 0.0f;
        float bestScore = -1.0e9f;
        for(SixViewCapture.Picture face : SixViewCapture.faces)
        {
            if(face == null)
            {
                continue;
            }
            projScratch.set(wx, wy, wz, 1.0f);
            face.viewProj.transform(projScratch);
            if(projScratch.w <= 1e-4f)
            {
                continue;
            }
            final float u = (projScratch.x / projScratch.w) * 0.5f + 0.5f;
            final float v = (projScratch.y / projScratch.w) * 0.5f + 0.5f;
            final float score = Math.min(Math.min(u, 1.0f - u), Math.min(v, 1.0f - v));
            if(score > bestScore)
            {
                bestScore = score;
                best = face;
                bestU = u;
                bestV = v;
            }
        }
        if(best == null)
        {
            rgba[o] = 0;
            rgba[o + 1] = 0;
            rgba[o + 2] = 0;
            rgba[o + 3] = 0;
            return;
        }
        SixViewCapture.sampleAtUv(best, bestU, bestV, rgbScratch);
        rgba[o] = (byte)rgbScratch[0];
        rgba[o + 1] = (byte)rgbScratch[1];
        rgba[o + 2] = (byte)rgbScratch[2];
        rgba[o + 3] = (byte)255;
    }

    /** A new picture arrived (render thread, up to frame rate): recolour every LED and publish. */
    private void publishLedColours()
    {
        final RoomSampleConfigReader.Config cfg = roomLastCfg;
        final Minecraft client = Minecraft.getInstance();
        if(cfg == null || !cfg.sixView() || !SixViewCapture.ready() || client == null || client.player == null)
        {
            return;
        }
        final long now = System.nanoTime();
        if(now - roomLastPublishNs < PUBLISH_INTERVAL_NS)
        {
            return;
        }
        final int[] important = roomLedFlats;
        final byte[] rgba = roomSampleRgbaBuffer;
        final int n = important.length;
        if(n == 0 || rgba.length != n * 4 || roomLedDirs.length != n * 3)
        {
            return;
        }
        /* The player's facing, once per publish (it was worked out again for every LED). */
        final double yaw = Math.toRadians(client.player.getYRot());
        final double fx = -Math.sin(yaw);
        final double fz = Math.cos(yaw);
        for(int i = 0; i < n; i++)
        {
            ledColour(fx, fz, rgba, i);
        }
        roomLastPublishNs = now;
        final long ms = System.currentTimeMillis();
        try
        {
            if(roomSampleFrameShmWriter.publishSparseLedTexels((int)(ms & 0x7FFFFFFFL), ms, cfg.configId, cfg.sizeX,
                    cfg.sizeY, RoomSampleCubemap.FACE_COUNT, important, rgba))
            {
                roomFramesSent++;
            }
        }
        catch(Exception e)
        {
            QuietCatch.debug(LOGGER, "LED colour publish failed", e);
        }
    }

    private void logRoomConfigState(RoomSampleConfigReader.Config cfg)
    {
        if(cfg == null || !cfg.isEnabled())
        {
            final long now = System.currentTimeMillis();
            if(now - lastWaitingForConfigLogMs >= 15000L)
            {
                lastWaitingForConfigLogMs = now;
                LOGGER.info("Waiting for room config from OpenRGB (select Minecraft effect with Room Ambilight, then join world)");
            }
            return;
        }
        if(cfg.configId == lastLoggedRoomConfigId)
        {
            return;
        }
        LOGGER.info("Room Ambilight: {} LED directions, game pictures {}x{} (read back at {}x{}), config id {}",
                cfg.hasImportantCells() ? cfg.importantFlatIndices.length : 0, cfg.sixViewSize, cfg.sixViewSize,
                Math.min(cfg.sixViewSize, cfg.sixViewRead), Math.min(cfg.sixViewSize, cfg.sixViewRead), cfg.configId);
        lastLoggedRoomConfigId = cfg.configId;
    }

    private void sendDamageEventIfNeeded(DatagramSocket socket, InetAddress address, LocalPlayer player) throws Exception
    {
        float health = player.getHealth();
        if(lastHealth >= 0.0f && health < lastHealth)
        {
            float amount = Math.max(0.0f, lastHealth - health);
            long age = System.currentTimeMillis() - DamageTelemetryState.lastPacketMs;
            float dx;
            float dy;
            float dz;
            if(age >= 0L && age <= DAMAGE_DIR_MAX_AGE_MS)
            {
                dx = DamageTelemetryState.lastDirX;
                dy = DamageTelemetryState.lastDirY;
                dz = DamageTelemetryState.lastDirZ;
            }
            else
            {
                dx = 0.0f;
                dy = 0.0f;
                dz = 1.0f;
            }
            String json = String.format(Locale.US,
                    "{\"version\":1,\"type\":\"damage_event\",\"timestamp_ms\":%d,\"source\":\"minecraft-fabric\",\"amount\":%.4f,\"dir_x\":%.5f,\"dir_y\":%.5f,\"dir_z\":%.5f}",
                    System.currentTimeMillis(),
                    amount,
                    dx,
                    dy,
                    dz);
            sendJson(socket, address, json);
        }
        lastHealth = health;
    }

    /* Sent on the render thread for every new frame: one reused buffer and packet instead of a
       formatted string, a byte array and a packet each time. Called under sharedUdpLock. */
    private static final StringBuilder notifyText = new StringBuilder(192);
    private static byte[] notifyBytes = new byte[256];
    private static final DatagramPacket notifyPacket = new DatagramPacket(new byte[1], 1);

    private static void sendRoomSampleShmNotify(DatagramSocket socket, InetAddress address, int frameId, long timestampMs, int configId) throws Exception
    {
        notifyText.setLength(0);
        notifyText.append("{\"version\":1,\"type\":\"room_sample_shm_notify\",\"timestamp_ms\":").append(timestampMs)
                .append(",\"source\":\"minecraft-fabric\",\"room_sample_frame_id\":").append(frameId)
                .append(",\"room_sample_config_id\":").append(configId).append('}');
        final int len = notifyText.length(); /* ASCII only: one byte per char */
        if(notifyBytes.length < len)
        {
            notifyBytes = new byte[len * 2];
        }
        for(int i = 0; i < len; i++)
        {
            notifyBytes[i] = (byte)notifyText.charAt(i);
        }
        notifyPacket.setData(notifyBytes, 0, len);
        notifyPacket.setAddress(address);
        notifyPacket.setPort(OpenRGBSenderConfig.get().port);
        socket.send(notifyPacket);
    }

    private static void sendJson(DatagramSocket socket, InetAddress address, String json) throws Exception
    {
        final int port = OpenRGBSenderConfig.get().port;
        byte[] data = json.getBytes(StandardCharsets.UTF_8);
        DatagramPacket packet = new DatagramPacket(data, data.length, address, port);
        socket.send(packet);
    }
}
