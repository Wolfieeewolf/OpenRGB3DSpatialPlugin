// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;

/** The plugin's room config (Game/RoomSampleFrameProtocol.h ConfigHeader + LED texel indices). */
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

    private RoomSampleConfigReader()
    {
    }

    /** The plugin's room config as it arrives through OpenRGB's SDK server (ConfigHeader, then the
        LED texel indices). Null if it is not a valid config. */
    static Config parse(byte[] bytes, int off, int len)
    {
        if(bytes == null || len < HEADER_BYTES || off < 0 || off + len > bytes.length)
        {
            return null;
        }
        final ByteBuffer buffer = ByteBuffer.wrap(bytes, off, len).slice().order(ByteOrder.LITTLE_ENDIAN);
        final int magic = buffer.getInt();
        final short version = buffer.getShort();
        final short headerBytes = buffer.getShort();
        buffer.getInt(); /* sequence */
        if(magic != CONFIG_MAGIC || version != VERSION || headerBytes != HEADER_BYTES)
        {
            return null;
        }

        final Config cfg = new Config();
        cfg.configId = buffer.getInt();
        cfg.flags = buffer.getInt();
        cfg.sizeX = buffer.getInt();
        cfg.sizeY = buffer.getInt();
        cfg.sizeZ = buffer.getInt();
        // Room bounds, effect origin and scale (40 bytes): the LED directions already carry them.
        buffer.position(buffer.position() + 40);
        // Heading (Facing: toward a display); then 3 unused floats, target_cells; reserved starts @ 92.
        final float heading = buffer.getFloat();
        cfg.headingDeg = Float.isFinite(heading) ? heading : 0.0f;
        cfg.options = buffer.getInt(OPTIONS_OFFSET);
        final int svs = buffer.getInt(SIX_VIEW_SIZE_OFFSET);
        cfg.sixViewSize = svs <= 0 ? 128 : Math.max(32, Math.min(2048, svs));
        final int svr = buffer.getInt(SIX_VIEW_READ_OFFSET);
        cfg.sixViewRead = svr <= 0 ? 256 : Math.max(16, Math.min(2048, svr));

        if((cfg.flags & FLAG_IMPORTANT_CELLS) != 0 && len > HEADER_BYTES)
        {
            int importantCount = buffer.getInt(IMPORTANT_COUNT_OFFSET);
            final int countInData = (len - HEADER_BYTES) / 4;
            if(importantCount <= 0 || importantCount > MAX_IMPORTANT_CELLS || importantCount > countInData)
            {
                importantCount = Math.min(MAX_IMPORTANT_CELLS, countInData);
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
        return cfg;
    }
}
