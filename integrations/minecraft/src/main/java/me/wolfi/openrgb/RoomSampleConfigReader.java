// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.NoSuchFileException;
import java.nio.file.Path;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.Arrays;

/** Reads plugin-published room grid config (Game/RoomSampleFrameProtocol.h). */
final class RoomSampleConfigReader
{
    static final int CONFIG_MAGIC = 0x52434647; // RCFG
    static final short VERSION = 1;
    static final int HEADER_BYTES = 128;
    static final int FLAG_ENABLED = 1 << 1;
    static final int FLAG_IMPORTANT_CELLS = 1 << 2;
    static final int FLAG_CUBEMAP = 1 << 4;
    static final int MAX_IMPORTANT_CELLS = 65536;
    /** Offset of reserved[0] where important_cell_count is stored when FLAG_IMPORTANT_CELLS is set. */
    static final int IMPORTANT_COUNT_OFFSET = 92;
    /** Option bits (reserved[8..11]). */
    static final int OPTIONS_OFFSET = 100;
    /** Option bit: LEDs from six game pictures around the player. */
    static final int OPT_SIX_VIEW = 2;
    /** Game picture size per side (uint32). */
    static final int SIX_VIEW_SIZE_OFFSET = 116;
    /** Read-back size (uint32; 0 = 256). */
    static final int SIX_VIEW_READ_OFFSET = 120;

    static final class Config
    {
        int configId;
        int flags;
        int sizeX;
        int sizeY;
        int sizeZ;
        /** Flat indices ((u * sy + v) * 6 + face) of the LED directions. */
        int[] importantFlatIndices = new int[0];
        /** Room forward turned from the room's -Z toward +X (right) by this many degrees. */
        float headingDeg;
        int options;
        int sixViewSize = 128;
        int sixViewRead = 256;

        boolean sixView()
        {
            return (options & OPT_SIX_VIEW) != 0;
        }

        boolean isEnabled()
        {
            return (flags & FLAG_ENABLED) != 0 && sizeX > 0 && sizeY > 0 && sizeZ > 0;
        }

        boolean hasImportantCells()
        {
            return (flags & FLAG_IMPORTANT_CELLS) != 0 && importantFlatIndices != null
                    && importantFlatIndices.length > 0;
        }

        boolean isCubemap()
        {
            return (flags & FLAG_CUBEMAP) != 0 && sizeX > 0 && sizeX == sizeY && sizeZ == RoomSampleCubemap.FACE_COUNT
                    && sizeX <= RoomSampleCubemap.FACE_SIZE_MAX;
        }
    }

    private Path configPath;
    private Config cached;
    private int cachedSequence = Integer.MIN_VALUE;
    private long cachedSize = -1L;
    private long cachedMtime = -1L;

    synchronized void ensurePath() throws IOException
    {
        if(configPath == null)
        {
            configPath = OpenRGBShmPaths.resolveFile("openrgb_mc_room_config.shm");
        }
    }

    synchronized Config readLatest() throws IOException
    {
        ensurePath();
        /* Called every client tick: one attribute read instead of three file-system calls. */
        BasicFileAttributes attrs = null;
        try
        {
            attrs = Files.readAttributes(configPath, BasicFileAttributes.class);
        }
        catch(NoSuchFileException e)
        {
            attrs = null;
        }
        if(attrs == null || !attrs.isRegularFile())
        {
            cached = null;
            cachedSequence = Integer.MIN_VALUE;
            cachedSize = -1L;
            cachedMtime = -1L;
            return null;
        }

        final long size = attrs.size();
        final long mtime = attrs.lastModifiedTime().toMillis();
        if(cached != null && size == cachedSize && mtime == cachedMtime)
        {
            return cached;
        }

        final byte[] bytes = Files.readAllBytes(configPath);
        if(bytes.length < HEADER_BYTES)
        {
            return null;
        }

        ByteBuffer buffer = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
        final int magic = buffer.getInt();
        final short version = buffer.getShort();
        final short headerBytes = buffer.getShort();
        final int sequence = buffer.getInt();
        if(magic != CONFIG_MAGIC || version != VERSION || headerBytes != HEADER_BYTES || (sequence & 1) != 0)
        {
            return null;
        }

        /* The plugin always writes sequence 2 once a write is complete, and a checkbox does not change
           the file size: the config id (a hash of everything) tells whether anything changed. */
        final int configId = buffer.getInt();
        if(cached != null && sequence == cachedSequence && size == cachedSize && configId == cached.configId)
        {
            cachedMtime = mtime;
            return cached;
        }

        final Config cfg = new Config();
        cfg.configId = configId;
        cfg.flags = buffer.getInt();
        cfg.sizeX = buffer.getInt();
        cfg.sizeY = buffer.getInt();
        cfg.sizeZ = buffer.getInt();
        // Room bounds, effect origin and scale (40 bytes): the LED directions already carry them.
        buffer.position(buffer.position() + 40);
        // Heading (Facing: toward a display); then 3 unused floats, target_cells; reserved starts @ 92.
        final float heading = buffer.getFloat();
        cfg.headingDeg = Float.isFinite(heading) ? heading : 0.0f;
        cfg.options = ByteBuffer.wrap(bytes, OPTIONS_OFFSET, 4).order(ByteOrder.LITTLE_ENDIAN).getInt();
        final int svs = ByteBuffer.wrap(bytes, SIX_VIEW_SIZE_OFFSET, 4).order(ByteOrder.LITTLE_ENDIAN).getInt();
        cfg.sixViewSize = svs <= 0 ? 128 : Math.max(32, Math.min(2048, svs));
        final int svr = ByteBuffer.wrap(bytes, SIX_VIEW_READ_OFFSET, 4).order(ByteOrder.LITTLE_ENDIAN).getInt();
        cfg.sixViewRead = svr <= 0 ? 256 : Math.max(16, Math.min(2048, svr));

        if((cfg.flags & FLAG_IMPORTANT_CELLS) != 0 && bytes.length > HEADER_BYTES)
        {
            int importantCount = ByteBuffer.wrap(bytes, IMPORTANT_COUNT_OFFSET, 4)
                    .order(ByteOrder.LITTLE_ENDIAN)
                    .getInt();
            final int countFromFile = (bytes.length - HEADER_BYTES) / 4;
            if(importantCount <= 0 || importantCount > MAX_IMPORTANT_CELLS || importantCount > countFromFile)
            {
                importantCount = Math.min(MAX_IMPORTANT_CELLS, countFromFile);
            }
            if(importantCount > 0)
            {
                buffer.position(HEADER_BYTES);
                final int cellCount = cfg.sizeX * cfg.sizeY * cfg.sizeZ;
                final int[] indices = new int[importantCount];
                int wrote = 0;
                for(int i = 0; i < importantCount; i++)
                {
                    final int flat = buffer.getInt();
                    if(flat >= 0 && flat < cellCount)
                    {
                        indices[wrote++] = flat;
                    }
                }
                cfg.importantFlatIndices = wrote == importantCount ? indices : Arrays.copyOf(indices, wrote);
            }
        }
        cached = cfg;
        cachedSequence = sequence;
        cachedSize = size;
        cachedMtime = mtime;
        return cfg;
    }
}
