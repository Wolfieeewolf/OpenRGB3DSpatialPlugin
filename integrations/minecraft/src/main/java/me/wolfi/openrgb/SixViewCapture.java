// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb;

import com.mojang.blaze3d.pipeline.RenderPipeline;
import com.mojang.blaze3d.pipeline.RenderTarget;
import com.mojang.blaze3d.pipeline.TextureTarget;
import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.renderpearl.api.GpuFormat;
import com.mojang.renderpearl.api.buffers.GpuBuffer;
import com.mojang.renderpearl.api.buffers.GpuBufferSlice;
import com.mojang.renderpearl.api.commands.CommandEncoder;
import com.mojang.renderpearl.api.commands.RenderPass;
import com.mojang.renderpearl.api.device.GpuDevice;
import com.mojang.renderpearl.api.pipeline.BindGroupLayout;
import com.mojang.renderpearl.api.pipeline.ColorTargetState;
import com.mojang.renderpearl.api.pipeline.PrimitiveTopology;
import com.mojang.renderpearl.api.pipeline.UniformType;
import com.mojang.renderpearl.api.textures.FilterMode;
import com.mojang.renderpearl.api.textures.GpuTexture;
import com.mojang.renderpearl.api.textures.GpuTextureView;
import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.List;
import java.util.Optional;
import net.minecraft.client.Camera;
import net.minecraft.client.CameraType;
import net.minecraft.client.Minecraft;
import net.minecraft.client.player.LocalPlayer;
import net.minecraft.client.renderer.GameRenderer;
import net.minecraft.client.renderer.RenderPassLayouts;
import net.minecraft.client.renderer.pipeline.RenderPipelines;
import net.minecraft.client.renderer.state.level.CameraRenderState;
import net.minecraft.resources.Identifier;
import org.joml.Matrix4f;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * Room Ambilight: six real game pictures around the player (a cube of 90-degree views), so every
 * LED takes a pixel the game actually drew, in every direction. Uses the game's own panorama mode
 * (the one behind its panorama screenshot): at the start of a frame the player is turned to a cube
 * face, the world is extracted and drawn into a small target of ours from the character's eyes (in
 * third person too), then everything is put back before the real frame. One face per frame, so each
 * face refreshes at frame rate / 6. Each picture is averaged down on the GPU and read back a frame
 * later (the game never waits). See Documentation/MinecraftSixView.md.
 */
final class SixViewCapture
{
    private static final Logger LOGGER = LoggerFactory.getLogger("openrgb-sender");
    /** The last shrink: colour, with the distance in alpha (colour_and_distance.fsh). */
    private static final RenderPipeline COLOUR_AND_DISTANCE = RenderPipeline.builder()
            .withLocation(Identifier.fromNamespaceAndPath("openrgb-minecraft-sender", "pipeline/colour_and_distance"))
            .withVertexShader("core/screentriangle")
            .withFragmentShader(Identifier.fromNamespaceAndPath("openrgb-minecraft-sender", "core/colour_and_distance"))
            .withBindGroupLayout(BindGroupLayout.builder()
                    .withUniform("InSampler", UniformType.COMBINED_IMAGE_SAMPLER)
                    .withUniform("DepthSampler", UniformType.COMBINED_IMAGE_SAMPLER)
                    .build())
            .withPrimitiveTopology(PrimitiveTopology.TRIANGLES)
            .withColorTargetState(ColorTargetState.DEFAULT)
            .build();
    /** Face size in pixels, from the plugin's "Picture size" (how detailed the game draws it). */
    static volatile int faceSize = 128;
    /** Read-back size in pixels, from the plugin's "Read-back size": the picture is averaged down to
        this on the GPU (exact 2x2 halving passes) before it is copied to the CPU. */
    static volatile int readSize = 256;
    private static int builtSize;
    private static int builtRead;
    private static final List<GpuTexture> chain = new ArrayList<>();
    private static final List<GpuTextureView> chainViews = new ArrayList<>();
    /** Called on the render thread whenever a new face is in. */
    static volatile Runnable onNewFace;

    /** Faces: 0 front, 1 right, 2 back, 3 left, 4 up, 5 down (the game's panorama order). */
    static final Picture[] faces = new Picture[6];

    static volatile boolean enabled;
    /** True only while our extra view is being drawn (the game then draws into our target). */
    static boolean active;

    private static RenderTarget target;
    /* One read-back buffer per side, so a new picture can be drawn every frame while earlier ones
       are still being copied back (a copy takes a few frames; waiting for it cut the rate to a third). */
    private static final GpuBuffer[] readBuffers = new GpuBuffer[6];
    private static final boolean[] slotPending = new boolean[6];
    private static final boolean[] slotDone = new boolean[6];
    private static final Matrix4f[] slotViewProj = new Matrix4f[6];
    private static int nextFace;
    private static boolean failed;
    /** Goes up when the buffers are rebuilt: a copy still on its way to an old one does not count. */
    private static int generation;

    /* Live stats, worked out each second (sent to the plugin in every frame's header). */
    static volatile int statViewsPerSec;
    static volatile int statViewMsX100;
    static volatile int statReadKBps;
    private static long statWindowStartMs;
    private static int statViews;
    private static long statNs;
    private static long statBytes;

    /** One read-back picture and the camera it was drawn with. Rows: 0 = bottom. */
    static final class Picture
    {
        int width;
        int height;
        byte[] rgba = new byte[0];
        final Matrix4f viewProj = new Matrix4f();
    }

    private SixViewCapture()
    {
    }

    /** Bilinear colour and distance (as colour_and_distance.fsh packs it) of a picture at (u, v), clamped to the picture, v = 0 at the bottom. */
    static void sampleAtUv(Picture f, float u, float v, int[] rgbaOut)
    {
        final float px = Math.max(0.0f, Math.min(1.0f, u)) * f.width - 0.5f;
        final float py = Math.max(0.0f, Math.min(1.0f, v)) * f.height - 0.5f;
        final int x0 = Math.max(0, Math.min(f.width - 1, (int)Math.floor(px)));
        final int y0 = Math.max(0, Math.min(f.height - 1, (int)Math.floor(py)));
        final int x1 = Math.min(f.width - 1, x0 + 1);
        final int y1 = Math.min(f.height - 1, y0 + 1);
        final float fx = Math.max(0.0f, Math.min(1.0f, px - x0));
        final float fy = Math.max(0.0f, Math.min(1.0f, py - y0));
        for(int c = 0; c < 4; c++)
        {
            final float a = texel(f, x0, y0, c) * (1 - fx) + texel(f, x1, y0, c) * fx;
            final float b = texel(f, x0, y1, c) * (1 - fx) + texel(f, x1, y1, c) * fx;
            rgbaOut[c] = Math.round(a * (1 - fy) + b * fy);
        }
    }

    private static int texel(Picture f, int x, int y, int c)
    {
        return f.rgba[(y * f.width + x) * 4 + c] & 0xFF;
    }

    static RenderTarget target()
    {
        return target;
    }

    static boolean ready()
    {
        for(Picture f : faces)
        {
            if(f == null)
            {
                return false;
            }
        }
        return true;
    }

    /** Start of a frame, before the game updates and draws it: draw one extra face. Everything the
        extra view changes (camera, window size, render state) is set again by the real frame. */
    static void beforeFrame(GameRenderer renderer)
    {
        if(!enabled && !active && target != null)
        {
            /* Switched off: give back the picture target (up to 2048 square with depth), the
               shrink chain and the read-back buffers instead of holding them until a size change. */
            release();
        }
        if(!enabled || failed || active || renderer.mainCamera().isPanoramicMode())
        {
            return; /* off, or this is our own pass (or the game's panorama screenshot) calling update() */
        }
        final Minecraft mc = Minecraft.getInstance();
        final LocalPlayer player = mc.player;
        if(mc.level == null || player == null)
        {
            return;
        }
        try
        {
            collect();
            if(slotPending[nextFace])
            {
                return; /* that side's copy is still on its way (rare): try again next frame */
            }
            final long t0 = System.nanoTime();
            drawFace(mc, renderer, player, nextFace);
            final long dt = System.nanoTime() - t0;
            statViews++;
            statNs += dt;
            statBytes += (long)builtRead * builtRead * 4L;
            final long nowMs = System.currentTimeMillis();
            if(statWindowStartMs == 0L)
            {
                statWindowStartMs = nowMs;
            }
            else if(nowMs - statWindowStartMs >= 1000L)
            {
                final double secs = (nowMs - statWindowStartMs) / 1000.0;
                statViewsPerSec = (int)Math.round(statViews / secs);
                statViewMsX100 = statViews > 0 ? (int)Math.round(statNs / 1.0e4 / statViews) : 0;
                statReadKBps = (int)Math.round(statBytes / 1024.0 / secs);
                statWindowStartMs = nowMs;
                statViews = 0;
                statNs = 0L;
                statBytes = 0L;
            }
            nextFace = (nextFace + 1) % 6;
        }
        catch(Throwable t)
        {
            failed = true;
            active = false;
            LOGGER.warn("Six-view capture disabled: {}", t.toString(), t);
        }
    }

    private static void drawFace(Minecraft mc, GameRenderer renderer, LocalPlayer player, int face)
    {
        final int size = Math.max(32, Math.min(2048, faceSize));
        final int read = Math.max(16, Math.min(size, readSize));
        if(target == null || builtSize != size || builtRead != read)
        {
            release();
            target = new TextureTarget("OpenRGB six-view", size, size, GpuFormat.RGBA8_UNORM, GpuFormat.D32_FLOAT);
            final GpuDevice device = RenderSystem.getDevice();
            /* Halving passes down to about twice the read-back size, then one pass to it. */
            int w = size;
            while(read < size && w / 2 >= read * 2)
            {
                w /= 2;
                addStage(device, w, false);
            }
            addStage(device, read, true);
            for(int i = 0; i < 6; i++)
            {
                readBuffers[i] = device.createBuffer(() -> "OpenRGB six-view read-back",
                        GpuBuffer.USAGE_MAP_READ | GpuBuffer.USAGE_COPY_DST, (long)read * read * 4L);
                slotViewProj[i] = new Matrix4f();
            }
            builtSize = size;
            builtRead = read;
            LOGGER.info("Six-view capture: {}x{} pictures, read back at {}x{} ({} GPU passes)", size, size, read, read,
                    chain.size());
        }
        final float xRot = player.getXRot();
        final float yRot = player.getYRot();
        final float xRotO = player.xRotO;
        final float yRotO = player.yRotO;
        final int ow = mc.getWindow().getWidth();
        final int oh = mc.getWindow().getHeight();
        final Camera camera = renderer.mainCamera();
        final CameraType cameraType = mc.options.getCameraType();
        try
        {
            /* Always from the character's eyes, also while the screen shows third person. */
            mc.options.setCameraType(CameraType.FIRST_PERSON);
            camera.enablePanoramicMode();
            mc.getWindow().setWidth(size);
            mc.getWindow().setHeight(size);
            switch(face)
            {
                case 0 -> { player.setYRot(yRot); player.setXRot(0.0f); }
                case 1 -> { player.setYRot((yRot + 90.0f) % 360.0f); player.setXRot(0.0f); }
                case 2 -> { player.setYRot((yRot + 180.0f) % 360.0f); player.setXRot(0.0f); }
                case 3 -> { player.setYRot((yRot - 90.0f) % 360.0f); player.setXRot(0.0f); }
                case 4 -> { player.setYRot(yRot); player.setXRot(-90.0f); }
                default -> { player.setYRot(yRot); player.setXRot(90.0f); }
            }
            player.yRotO = player.getYRot();
            player.xRotO = player.getXRot();
            active = true;
            if(renderer.mainRenderTarget() != target)
            {
                /* Our target hook did not apply: drawing now would land on the real frame. */
                failed = true;
                LOGGER.warn("Six-view capture disabled: could not redirect the game's render target");
                return;
            }
            renderer.update(mc.getDeltaTracker());
            renderer.extract(mc.getDeltaTracker(), true);
            renderer.renderLevel();

            final CameraRenderState cam = renderer.gameRenderState().levelRenderState.cameraRenderState;
            /* Camera-relative (rotation only): an LED direction projects straight onto it. */
            slotViewProj[face].set(cam.projectionMatrix).mul(cam.viewRotationMatrix);
            final CommandEncoder encoder = RenderSystem.getDevice().createCommandEncoder();
            GpuTextureView source = target.getColorTextureView();
            for(int i = 0; i < chainViews.size(); i++)
            {
                final GpuTextureView dst = chainViews.get(i);
                final boolean last = i == chainViews.size() - 1;
                try(RenderPass pass = encoder.createRenderPass(() -> "OpenRGB six-view shrink",
                        RenderPassLayouts.COLOR_ONLY, dst, Optional.empty()))
                {
                    RenderSystem.bindDefaultUniforms(pass);
                    pass.setPipeline(RenderSystem.getCompiledPipeline(last ? COLOUR_AND_DISTANCE : RenderPipelines.TRACY_BLIT,
                            pass.activeSubpass()));
                    pass.setUniform("InSampler", source, RenderSystem.getSamplerCache().getClampToEdge(FilterMode.LINEAR));
                    if(last)
                    {
                        pass.setUniform("DepthSampler", target.getDepthTextureView(),
                                RenderSystem.getSamplerCache().getClampToEdge(FilterMode.NEAREST));
                    }
                    pass.draw(3, 1, 0, 0);
                }
                source = dst;
            }
            final GpuTexture readFrom = chain.get(chain.size() - 1);
            slotDone[face] = false;
            slotPending[face] = true;
            final int copyGeneration = generation;
            encoder.copyTextureToBuffer(readFrom, readBuffers[face], 0L, 0);
            RenderSystem.queueFencedTask(() ->
            {
                if(copyGeneration == generation)
                {
                    slotDone[face] = true;
                }
            });
        }
        finally
        {
            active = false;
            player.setXRot(xRot);
            player.setYRot(yRot);
            player.xRotO = xRotO;
            player.yRotO = yRotO;
            mc.getWindow().setWidth(ow);
            mc.getWindow().setHeight(oh);
            camera.disablePanoramicMode();
            mc.options.setCameraType(cameraType);
        }
    }

    /** Read every side whose copy has finished; recolour the LEDs once if any arrived. */
    private static void collect()
    {
        boolean any = false;
        final int bytes = builtRead * builtRead * 4;
        for(int i = 0; i < 6; i++)
        {
            if(!slotPending[i] || !slotDone[i] || readBuffers[i] == null)
            {
                continue;
            }
            Picture f = faces[i];
            if(f == null)
            {
                f = new Picture();
            }
            if(f.rgba.length != bytes)
            {
                f.rgba = new byte[bytes];
            }
            try(GpuBufferSlice.MappedView view = readBuffers[i].map(true, false))
            {
                final ByteBuffer data = view.data();
                data.get(0, f.rgba, 0, bytes);
            }
            f.width = builtRead;
            f.height = builtRead;
            f.viewProj.set(slotViewProj[i]);
            faces[i] = f;
            slotPending[i] = false;
            any = true;
        }
        final Runnable r = onNewFace;
        if(any && r != null && ready())
        {
            r.run();
        }
    }

    private static void addStage(GpuDevice device, int s, boolean last)
    {
        int usage = GpuTexture.USAGE_RENDER_ATTACHMENT | GpuTexture.USAGE_TEXTURE_BINDING;
        if(last)
        {
            usage |= GpuTexture.USAGE_COPY_SRC;
        }
        final GpuTexture tex = device.createTexture("OpenRGB six-view " + s, usage, GpuFormat.RGBA8_UNORM, s, s, 1, 1);
        chain.add(tex);
        chainViews.add(device.createTextureView(tex));
    }

    private static void release()
    {
        generation++;
        builtSize = 0;
        builtRead = 0;
        for(GpuTextureView v : chainViews)
        {
            try { v.close(); } catch(Throwable ignored) { }
        }
        for(GpuTexture t : chain)
        {
            try { t.close(); } catch(Throwable ignored) { }
        }
        chainViews.clear();
        chain.clear();
        if(target != null)
        {
            target.destroyBuffers();
            target = null;
        }
        for(int i = 0; i < 6; i++)
        {
            if(readBuffers[i] != null)
            {
                readBuffers[i].close();
                readBuffers[i] = null;
            }
            slotPending[i] = false;
            slotDone[i] = false;
        }
        java.util.Arrays.fill(faces, null);
    }
}
