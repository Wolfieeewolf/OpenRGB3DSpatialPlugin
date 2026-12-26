// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb.mixin;

import me.wolfi.openrgb.DamageTelemetryState;
import net.minecraft.client.Minecraft;
import net.minecraft.client.multiplayer.ClientLevel;
import net.minecraft.client.multiplayer.ClientPacketListener;
import net.minecraft.world.entity.Entity;
import net.minecraft.network.protocol.game.ClientboundDamageEventPacket;
import net.minecraft.world.phys.Vec3;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Unique;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(ClientPacketListener.class)
public class ClientPlayNetworkHandlerMixin
{
    @Inject(method = "handleDamageEvent", at = @At("HEAD"))
    private void openrgb$captureDamageDirection(ClientboundDamageEventPacket packet, CallbackInfo ci)
    {
        Minecraft client = Minecraft.getInstance();
        if(client.player == null || client.level == null || packet.entityId() != client.player.getId())
        {
            return;
        }

        DamageTelemetryState.setHitFrom(openrgb$source(client.level, packet), client.player.getEyePosition());
    }

    /** Where the hit came from, or null when nothing in the world did it (falling, fire, hunger). */
    @Unique
    private static Vec3 openrgb$source(ClientLevel level, ClientboundDamageEventPacket packet)
    {
        if(packet.sourcePosition().isPresent())
        {
            return packet.sourcePosition().get();
        }
        Entity by = level.getEntity(packet.sourceDirectId());
        if(by == null)
        {
            by = level.getEntity(packet.sourceCauseId());
        }
        return by == null ? null : by.getBoundingBox().getCenter();
    }
}
