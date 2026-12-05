// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftDurabilityEffect3D.h"

REGISTER_EFFECT_3D(MinecraftDurabilityEffect3D);

MinecraftDurabilityEffect3D::MinecraftDurabilityEffect3D(QWidget* parent)
    : MinecraftSubEffect3D(MinecraftGame::ChDurability, "Durability", parent)
{
}

EffectInfo3D MinecraftDurabilityEffect3D::GetEffectInfo() const
{
    EffectInfo3D info = BaseMinecraftEffectInfo();
    info.effect_type = SPATIAL_EFFECT_MC_DURABILITY;
    info.effect_description = "Main-hand item durability from the Fabric mod. Stack per controller.";
    return info;
}
