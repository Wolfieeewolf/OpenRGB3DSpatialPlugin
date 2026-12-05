// SPDX-License-Identifier: GPL-2.0-or-later
package me.wolfi.openrgb;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/**
 * Packs one Room Ambilight frame (Game/RoomSampleFrameProtocol.h FrameHeader + sparse LED texels:
 * 64 + 4 + 8 bytes per LED) and hands it to the OpenRGB SDK link. Render thread; never blocks.
 */
final class RoomSampleFramePacker
{
    static final int FRAME_MAGIC = 0x5253414D; // RSAM
    static final short VERSION = 1;
    static final int HEADER_BYTES = 64;
    static final int FLAG_SPARSE_LED_TEXELS = 1 << 7;

    private RoomSampleFramePacker()
    {
    }

    /** {@code ledRgba} is compact (important.length × 4). */
    static boolean send(OpenRGBSdkLink link,
                        int frameId,
                        long timestampMs,
                        int configId,
                        int sizeX,
                        int sizeY,
                        int sizeZ,
                        int[] important,
                        byte[] ledRgba)
    {
        if(important == null || ledRgba == null || important.length == 0)
        {
            return false;
        }
        final int count = important.length;
        final int denseBytes = sizeX * sizeY * sizeZ * 4;
        if(ledRgba.length < count * 4 || denseBytes <= 0)
        {
            return false;
        }
        final int storedSize = 4 + count * 8;
        final byte[] frame = link.frameBuffer(HEADER_BYTES + storedSize);
        final ByteBuffer buffer = ByteBuffer.wrap(frame).order(ByteOrder.LITTLE_ENDIAN);
        buffer.putInt(FRAME_MAGIC);
        buffer.putShort(VERSION);
        buffer.putShort((short)HEADER_BYTES);
        buffer.putInt(0); /* sequence: unused (each frame is one whole packet) */
        buffer.putInt(frameId);
        buffer.putLong(timestampMs);
        buffer.putInt(configId);
        buffer.putInt(sizeX);
        buffer.putInt(sizeY);
        buffer.putInt(sizeZ);
        buffer.putInt(denseBytes);
        buffer.putInt(storedSize);
        buffer.putInt(FLAG_SPARSE_LED_TEXELS);
        /* Live stats for the plugin's status card (reserved[0..11]). */
        final net.minecraft.client.Minecraft mc = net.minecraft.client.Minecraft.getInstance();
        buffer.putShort((short)Math.min(65535, mc != null ? mc.getFps() : 0));
        final boolean six = SixViewCapture.enabled;
        buffer.putShort((short)Math.min(65535, six ? SixViewCapture.statViewsPerSec : 0));
        buffer.putShort((short)Math.min(65535, six ? SixViewCapture.statViewMsX100 : 0));
        buffer.putShort((short)Math.min(65535, six ? SixViewCapture.faceSize : 0));
        buffer.putInt(six ? SixViewCapture.statReadKBps : 0);
        buffer.putInt(count);
        for(int i = 0; i < count; i++)
        {
            buffer.putInt(important[i]);
            final int o = i * 4;
            buffer.put(ledRgba[o]);
            buffer.put(ledRgba[o + 1]);
            buffer.put(ledRgba[o + 2]);
            buffer.put(ledRgba[o + 3]);
        }
        return link.postFrame(frame);
    }
}
