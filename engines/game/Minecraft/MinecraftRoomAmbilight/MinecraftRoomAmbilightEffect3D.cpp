// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftRoomAmbilightEffect3D.h"

REGISTER_EFFECT_3D(MinecraftRoomAmbilightEffect3D);

MinecraftRoomAmbilightEffect3D::MinecraftRoomAmbilightEffect3D(QWidget* parent)
    : MinecraftSubEffect3D(MinecraftGame::ChRoomAmbilight, "Room Ambilight", parent)
{
    // Sharpness 0 = passthrough. Higher = more contrast.
    effect_sharpness = 0;
}

EffectInfo3D MinecraftRoomAmbilightEffect3D::GetEffectInfo() const
{
    EffectInfo3D info = BaseMinecraftEffectInfo();
    info.effect_type = SPATIAL_EFFECT_MC_ROOM_AMBILIGHT;
    info.effect_description =
        "Room LEDs take their colours from six game pictures drawn around the player. "
        "Requires the Fabric mod (0.12.0 or newer) and OpenRGB's SDK server running. "
        "Place a reference point at eye height and set this effect's 3D origin there. "
        "Use Output shaping → Smoothing only if LEDs flicker.";
    return info;
}
