// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftHealthEffect3D.h"

REGISTER_EFFECT_3D(MinecraftHealthEffect3D);

MinecraftHealthEffect3D::MinecraftHealthEffect3D(QWidget* parent)
    : MinecraftSubEffect3D(MinecraftGame::ChHealth, "Health", parent)
{
}

EffectInfo3D MinecraftHealthEffect3D::GetEffectInfo() const
{
    EffectInfo3D info = BaseMinecraftEffectInfo();
    info.effect_type = SPATIAL_EFFECT_MC_HEALTH;
    info.effect_description =
        "Health from the Fabric mod (through OpenRGB's SDK server): gradient or per-heart strip. Stack per controller.";
    return info;
}
