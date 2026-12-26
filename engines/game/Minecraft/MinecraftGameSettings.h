// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MINECRAFTGAMESETTINGS_H
#define MINECRAFTGAMESETTINGS_H

#include "RGBController.h"
#include <nlohmann/json.hpp>
#include <cstdint>

namespace MinecraftGame
{

constexpr std::uint32_t ChHealth = 1u << 0;
constexpr std::uint32_t ChHunger = 1u << 1;
constexpr std::uint32_t ChAir = 1u << 2;
constexpr std::uint32_t ChDurability = 1u << 3;
constexpr std::uint32_t ChDamage = 1u << 4;
constexpr std::uint32_t ChRoomAmbilight = 1u << 7;

inline bool HasChannel(std::uint32_t mask, std::uint32_t bit)
{
    return (mask & bit) != 0u;
}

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
    bool health_per_heart_strip = false;
    bool health_per_heart_indexed = false;
    int health_leds_per_heart = 1;
    int health_strip_axis = 0;
    bool health_strip_invert = false;
    bool hunger_per_strip = false;
    bool air_per_strip = false;
    bool durability_per_strip = false;
    float hunger_mix = 0.45f;
    float air_mix = 0.55f;
    float durability_mix = 0.50f;
    float damage_directional_mix = 0.80f;
    float damage_dir_sharpness = 1.35f;
};

void SettingsToJson(const Settings& s, nlohmann::json& out);
void SettingsFromJson(const nlohmann::json& j, Settings& s);

}

#endif
