// SPDX-License-Identifier: GPL-2.0-or-later

package me.wolfi.openrgb;

import net.minecraft.world.phys.Vec3;

/**
 * Where the last hit came from, for the damage event. Filled by a read-only mixin on
 * {@code ClientPacketListener.handleDamageEvent}; it never cancels or changes the game's own handling.
 */
public final class DamageTelemetryState
{
    /** How long the health drop may follow the hit. */
    private static final long MAX_AGE_MS = 450L;

    private static volatile Vec3 direction = Vec3.ZERO;
    private static volatile long hitMs = 0L;

    private DamageTelemetryState()
    {
    }

    public static void setHitFrom(Vec3 source, Vec3 eye)
    {
        direction = source == null ? Vec3.ZERO : source.subtract(eye).normalize();
        hitMs = System.currentTimeMillis();
    }

    /** From the player's eyes to what hit them; zero when nothing did. */
    public static Vec3 recentDirection()
    {
        return System.currentTimeMillis() - hitMs <= MAX_AGE_MS ? direction : Vec3.ZERO;
    }
}
