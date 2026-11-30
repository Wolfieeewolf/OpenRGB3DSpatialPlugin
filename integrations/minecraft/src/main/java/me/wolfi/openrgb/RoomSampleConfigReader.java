// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;

/** Reads plugin-published room grid config (Game/RoomSampleFrameProtocol.h). */
final class RoomSampleConfigReader
{
    static final int CONFIG_MAGIC = 0x52434647; // RCFG
    static final short VERSION = 1;
    static final int HEADER_BYTES = 128;
    static final int FLAG_ENABLED = 1 << 1;
    static final int FLAG_IMPORTANT_CELLS = 1 << 2;
    static final int FLAG_SKY_ENABLED = 1 << 3;
    static final int FLAG_CUBEMAP = 1 << 4;
    static final int MAX_IMPORTANT_CELLS = 65536;
    /** Offset of reserved[0] where important_cell_count is stored when FLAG_IMPORTANT_CELLS is set. */
    static final int IMPORTANT_COUNT_OFFSET = 92;
    /** reserved[4..7] — UV texture max dim published by the plugin (64…4096). */
    static final int UV_MAX_DIM_OFFSET = 96;
    static final int UV_DIM_DEFAULT = 512;
    /** Option bits (plugin 0.2.1+); 0 from older plugins = rays only. */
    static final int OPTIONS_OFFSET = 100;
    /** Picture edge blend, fraction of the screen from each edge (float). */
    static final int SCREEN_EDGE_OFFSET = 104;
    static final int OPT_SCREEN_CAPTURE = 1;
    /** Picture width before read-back (uint32; 0 from older plugins = default). */
    static final int SCREEN_WIDTH_OFFSET = 108;
    /** How far LED rays look, in blocks (uint32; 0 from older plugins = to the room walls only). */
    static final int VIEW_DISTANCE_OFFSET = 112;


    static final class Config
    {
        int configId;
        int flags;
        int sizeX;
        int sizeY;
        int sizeZ;
        float roomMinX;
        float roomMinY;
        float roomMinZ;
        float roomMaxX;
        float roomMaxY;
        float roomMaxZ;
        float effectOriginX;
        float effectOriginY;
        float effectOriginZ;
        float roomToWorldScale;
        /** Flat indices (ix*sy+iy)*sz+iz covering active LEDs (+ neighbours). Empty = full grid. */
        int[] importantFlatIndices = new int[0];
        /** Block UV sample max side (64/128/256/512/1024). Default HQ experiment = 512. */
        int uvTextureMaxDim = UV_DIM_DEFAULT;
        /** Room forward turned from the room's -Z toward +X (right) by this many degrees. */
        float headingDeg;
        int options;
        float screenEdge = 0.15f;
        int screenWidth = 320;
        /** Blocks; rays look at least this far (0 = to the room walls only). */
        float viewDistance;

        boolean screenCapture()
        {
            return (options & OPT_SCREEN_CAPTURE) != 0;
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

        boolean isSkyEnabled()
        {
            return (flags & FLAG_SKY_ENABLED) != 0;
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
        if(!Files.isRegularFile(configPath))
        {
            cached = null;
            cachedSequence = Integer.MIN_VALUE;
            cachedSize = -1L;
            cachedMtime = -1L;
            return null;
        }

        final long size = Files.size(configPath);
        final long mtime = Files.getLastModifiedTime(configPath).toMillis();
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
        cfg.roomMinX = buffer.getFloat();
        cfg.roomMinY = buffer.getFloat();
        cfg.roomMinZ = buffer.getFloat();
        cfg.roomMaxX = buffer.getFloat();
        cfg.roomMaxY = buffer.getFloat();
        cfg.roomMaxZ = buffer.getFloat();
        cfg.effectOriginX = buffer.getFloat();
        cfg.effectOriginY = buffer.getFloat();
        cfg.effectOriginZ = buffer.getFloat();
        cfg.roomToWorldScale = buffer.getFloat();
        // Heading (Facing: toward a display), then position offsets (unused, always 0).
        final float heading = buffer.getFloat();
        cfg.headingDeg = Float.isFinite(heading) ? heading : 0.0f;
        buffer.getFloat();
        buffer.getFloat();
        buffer.getFloat();
        // target_cells @ 88, reserved starts @ 92
        cfg.uvTextureMaxDim = snapUvTextureDim(
                ByteBuffer.wrap(bytes, UV_MAX_DIM_OFFSET, 4)
                        .order(ByteOrder.LITTLE_ENDIAN)
                        .getInt());

        cfg.options = ByteBuffer.wrap(bytes, OPTIONS_OFFSET, 4).order(ByteOrder.LITTLE_ENDIAN).getInt();
        final float edge = ByteBuffer.wrap(bytes, SCREEN_EDGE_OFFSET, 4).order(ByteOrder.LITTLE_ENDIAN).getFloat();
        cfg.screenEdge = Float.isFinite(edge) ? Math.max(0.0f, Math.min(0.5f, edge)) : 0.15f;
        final int sw = ByteBuffer.wrap(bytes, SCREEN_WIDTH_OFFSET, 4).order(ByteOrder.LITTLE_ENDIAN).getInt();
        cfg.screenWidth = sw <= 0 ? 320 : Math.max(64, Math.min(1280, sw));
        final int vd = ByteBuffer.wrap(bytes, VIEW_DISTANCE_OFFSET, 4).order(ByteOrder.LITTLE_ENDIAN).getInt();
        cfg.viewDistance = Math.max(0, Math.min(64, vd));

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

    static int snapUvTextureDim(int dim)
    {
        if(dim <= 0)
        {
            return UV_DIM_DEFAULT;
        }
        final int[] steps = {64, 128, 256, 512, 720, 1024, 1080, 2048, 4096};
        int best = UV_DIM_DEFAULT;
        int bestDist = Integer.MAX_VALUE;
        for(int step : steps)
        {
            final int d = Math.abs(dim - step);
            if(d < bestDist)
            {
                bestDist = d;
                best = step;
            }
        }
        return best;
    }
}
