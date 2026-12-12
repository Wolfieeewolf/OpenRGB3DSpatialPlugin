// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb.mixin;

import com.mojang.blaze3d.pipeline.RenderTarget;
import me.wolfi.openrgb.SixViewHook;
import net.minecraft.client.renderer.GameRenderer;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

/** Six-view: while our extra face is drawn, the game draws into our target and skips the hand/HUD. */
@Mixin(GameRenderer.class)
public abstract class GameRendererSixViewMixin
{
    /** Start of a frame (the game updates the camera first): draw one extra face before it. */
    @Inject(method = "update", at = @At("HEAD"))
    private void openrgb$sixViewBeforeFrame(CallbackInfo ci)
    {
        SixViewHook.beforeFrame((GameRenderer)(Object)this);
    }

    /** While our face is drawn, the world goes into our target instead of the screen's. */
    @Inject(method = "mainRenderTarget", at = @At("HEAD"), cancellable = true, require = 0)
    private void openrgb$sixViewTarget(CallbackInfoReturnable<RenderTarget> cir)
    {
        final RenderTarget t = SixViewHook.activeTarget();
        if(t != null)
        {
            cir.setReturnValue(t);
        }
    }

    /** No hand or screen effects in our faces (they would draw on the real frame). */
    @Inject(method = "render3dHud", at = @At("HEAD"), cancellable = true, require = 0)
    private void openrgb$sixViewNoHud(CallbackInfo ci)
    {
        if(SixViewHook.activeTarget() != null)
        {
            ci.cancel();
        }
    }
}
