// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb.mixin;

import me.wolfi.openrgb.SixViewHook;
import net.minecraft.client.renderer.LightmapRenderStateExtractor;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * Six-view: our extra face must not take the game's lightmap refresh. The extractor clears its
 * once-per-tick "needs update" flag when it runs, and only the real frame uploads the lightmap, so
 * running it in our pass left the world lit by a stale lightmap (night light under a day sky after
 * sleeping). Our face uses the lightmap the game already has.
 */
@Mixin(LightmapRenderStateExtractor.class)
public abstract class LightmapExtractorSixViewMixin
{
    @Inject(method = "extract", at = @At("HEAD"), cancellable = true)
    private void openrgb$sixViewKeepLightmapUpdate(CallbackInfo ci)
    {
        if(SixViewHook.activeTarget() != null)
        {
            ci.cancel();
        }
    }
}
