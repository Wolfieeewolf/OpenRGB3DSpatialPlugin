// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftRoomAmbilightEffect3D.h"
#include "../MinecraftGame.h"

#include <algorithm>

REGISTER_EFFECT_3D(MinecraftRoomAmbilightEffect3D);

MinecraftRoomAmbilightEffect3D::MinecraftRoomAmbilightEffect3D(QWidget* parent)
    : MinecraftSubEffect3D(MinecraftGame::ChRoomAmbilight, "Room Ambilight", parent)
{
    // Temporal blend washes grass/sky into muddy teal — default off; user can raise if needed.
    effect_smoothing = 0;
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

std::vector<RGBColor> MinecraftRoomAmbilightEffect3D::TakeLights(const LightSet& set, bool canvas)
{
    std::vector<RGBColor> colors = MinecraftSubEffect3D::TakeLights(set, canvas);
    std::vector<RGBColor>& shown = shown_[canvas ? 1 : 0];
    if(GetSmoothing() == 0 || shown.size() != colors.size())
    {
        shown = colors;
        return colors;
    }
    /* The slider's 0–100 keeps up to 88% of the frame before (soft, not sluggish). */
    const float keep = std::clamp((float)GetSmoothing() / 100.0f, 0.0f, 1.0f) * 0.88f;
    for(std::size_t i = 0; i < colors.size(); ++i)
    {
        colors[i] = MinecraftGame::LerpColor(colors[i], shown[i], keep);
    }
    shown = colors;
    return colors;
}
