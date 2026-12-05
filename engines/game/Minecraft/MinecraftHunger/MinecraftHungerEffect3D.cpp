// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftHungerEffect3D.h"

REGISTER_EFFECT_3D(MinecraftHungerEffect3D);

MinecraftHungerEffect3D::MinecraftHungerEffect3D(QWidget* parent)
    : MinecraftSubEffect3D(MinecraftGame::ChHunger, "Hunger", parent)
{
}

EffectInfo3D MinecraftHungerEffect3D::GetEffectInfo() const
{
    EffectInfo3D info = BaseMinecraftEffectInfo();
    info.effect_type = SPATIAL_EFFECT_MC_HUNGER;
    info.effect_description = "Hunger gradient from the Fabric mod. Stack per controller.";
    return info;
}
