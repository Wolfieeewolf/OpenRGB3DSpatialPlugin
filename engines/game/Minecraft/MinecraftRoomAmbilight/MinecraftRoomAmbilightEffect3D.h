// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MINECRAFTROOMAMBILIGHTEFFECT3D_H
#define MINECRAFTROOMAMBILIGHTEFFECT3D_H

#include "../MinecraftSubEffect3D.h"
#include "EffectRegisterer3D.h"

#include <vector>

class MinecraftRoomAmbilightEffect3D : public MinecraftSubEffect3D
{
    Q_OBJECT

public:
    explicit MinecraftRoomAmbilightEffect3D(QWidget* parent = nullptr);

    EFFECT_REGISTERER_3D_GAME("MinecraftRoomAmbilight", "Room Ambilight", "minecraft", "Minecraft",
                              []() { return new MinecraftRoomAmbilightEffect3D; })

    EffectInfo3D GetEffectInfo() const override;
    std::vector<RGBColor> TakeLights(const LightSet& set, bool canvas) override;

private:
    /** Last frame's colours, for Output shaping → Smoothing: the room's lights and a relay's emitters. */
    std::vector<RGBColor> shown_[2];
};

#endif
