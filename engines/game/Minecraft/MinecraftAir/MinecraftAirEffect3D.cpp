// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftAirEffect3D.h"

REGISTER_EFFECT_3D(MinecraftAirEffect3D);

MinecraftAirEffect3D::MinecraftAirEffect3D(QWidget* parent)
    : MinecraftSubEffect3D(MinecraftGame::ChAir, "Air", parent)
{
}

EffectInfo3D MinecraftAirEffect3D::GetEffectInfo() const
{
    EffectInfo3D info = BaseMinecraftEffectInfo();
    info.effect_type = SPATIAL_EFFECT_MC_AIR;
    info.effect_description = "Air/breathing gradient from the Fabric mod. Stack per controller.";
    return info;
}
