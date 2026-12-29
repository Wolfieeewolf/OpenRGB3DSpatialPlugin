// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MINECRAFTGAMESETTINGS_H
#define MINECRAFTGAMESETTINGS_H

#include "RGBController.h"
#include <nlohmann/json.hpp>

namespace MinecraftGame
{

/** What one Minecraft effect shows. */
enum class Shows
{
    Health,
    Hunger,
    Air,
    Durability,
    Damage,
    RoomAmbilight,
};

/** How health, hunger, air and the tool in your hand are shown. */
enum VitalAs
{
    VitalOneColour = 0,
    VitalBarInRoom = 1,
    VitalBarPerDevice = 2,
};

struct Settings
{
    float damage_flash_decay_s = 0.35f;
    /** Which way is "straight ahead" in the game: 0 = the room's front (-Z), 1 = toward a display. */
    int room_ambilight_facing = 0;
    /** Display plane id for facing 1 (the screen you play on); -1 = the first one. */
    int room_ambilight_facing_display_id = -1;
    /** Size of each of the six game pictures drawn around the player, in pixels. */
    int room_ambilight_six_view_size = 512;
    /** Read-back size: each picture is averaged down to this on the GPU before it is copied. */
    int room_ambilight_six_view_read = 256;
    /** How far pale colours go back to their full colour, 0..1. They stay as bright; white stays white. */
    float room_ambilight_colour_boost = 0.6f;
    /** How much a light shows only what is as close in the game as the light is in the room, 0..1.
     *  0 = whatever the game shows in its direction, however far away. */
    float room_ambilight_real_distance = 1.0f;
    float damage_flash_strength = 1.0f;
    int vital_as = VitalOneColour;
    /** Which way a bar runs through the room: 0 = the longest, 1..3 = X, Y, Z. */
    int bar_axis = 0;
    bool bar_reversed = false;
    float damage_directional_mix = 0.80f;
    float damage_dir_sharpness = 1.35f;
};

void SettingsToJson(const Settings& s, nlohmann::json& out);
void SettingsFromJson(const nlohmann::json& j, Settings& s);

}

#endif
