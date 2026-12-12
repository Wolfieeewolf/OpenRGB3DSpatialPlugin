// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb;

import com.mojang.blaze3d.pipeline.RenderTarget;
import net.minecraft.client.renderer.GameRenderer;

/** Public entry points for the six-view mixin (the capture itself stays package-private). */
public final class SixViewHook
{
    private SixViewHook()
    {
    }

    public static void beforeFrame(GameRenderer renderer)
    {
        SixViewCapture.beforeFrame(renderer);
    }

    public static RenderTarget activeTarget()
    {
        return SixViewCapture.active ? SixViewCapture.target() : null;
    }
}
