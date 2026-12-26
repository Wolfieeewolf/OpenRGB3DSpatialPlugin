// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftGameSettings.h"

#include <algorithm>
#include <cstdlib>
#include <initializer_list>

namespace MinecraftGame
{

static void put_bool(nlohmann::json& j, const char* k, bool v) { j[k] = v; }
static void put_f(nlohmann::json& j, const char* k, float v) { j[k] = v; }
static bool get_bool(const nlohmann::json& j, const char* k, bool d)
{
    return j.contains(k) && j[k].is_boolean() ? j[k].get<bool>() : d;
}
static float get_f(const nlohmann::json& j, const char* k, float d)
{
    return j.contains(k) && j[k].is_number() ? j[k].get<float>() : d;
}
/** The allowed value closest to v (the settings combo boxes only offer these). */
static int nearest_of(int v, std::initializer_list<int> allowed)
{
    int best = *allowed.begin();
    for(int a : allowed)
    {
        if(std::abs(a - v) < std::abs(best - v))
        {
            best = a;
        }
    }
    return best;
}
static void put_i(nlohmann::json& j, const char* k, int v) { j[k] = v; }
static int get_i(const nlohmann::json& j, const char* k, int d)
{
    if(!j.contains(k) || !j[k].is_number())
    {
        return d;
    }
    if(j[k].is_number_integer())
    {
        return j[k].get<int>();
    }
    return (int)j[k].get<double>();
}

void SettingsToJson(const Settings& s, nlohmann::json& j)
{
    put_f(j, "damage_flash_decay_s", s.damage_flash_decay_s);
    put_i(j, "room_ambilight_facing", s.room_ambilight_facing);
    put_i(j, "room_ambilight_facing_display_id", s.room_ambilight_facing_display_id);
    put_i(j, "room_ambilight_six_view_size", s.room_ambilight_six_view_size);
    put_i(j, "room_ambilight_six_view_read", s.room_ambilight_six_view_read);
    put_f(j, "room_ambilight_colour_boost", s.room_ambilight_colour_boost);
    put_f(j, "room_ambilight_real_distance", s.room_ambilight_real_distance);
    put_f(j, "damage_flash_strength", s.damage_flash_strength);
    put_bool(j, "health_per_heart_strip", s.health_per_heart_strip);
    put_bool(j, "health_per_heart_indexed", s.health_per_heart_indexed);
    put_i(j, "health_leds_per_heart", s.health_leds_per_heart);
    put_i(j, "health_strip_axis", s.health_strip_axis);
    put_bool(j, "health_strip_invert", s.health_strip_invert);
    put_bool(j, "hunger_per_strip", s.hunger_per_strip);
    put_bool(j, "air_per_strip", s.air_per_strip);
    put_bool(j, "durability_per_strip", s.durability_per_strip);
    put_f(j, "hunger_mix", s.hunger_mix);
    put_f(j, "air_mix", s.air_mix);
    put_f(j, "durability_mix", s.durability_mix);
    put_f(j, "damage_directional_mix", s.damage_directional_mix);
    put_f(j, "damage_dir_sharpness", s.damage_dir_sharpness);
}

void SettingsFromJson(const nlohmann::json& j, Settings& s)
{
    s.damage_flash_decay_s = get_f(j, "damage_flash_decay_s", s.damage_flash_decay_s);
    s.room_ambilight_facing = std::clamp(get_i(j, "room_ambilight_facing", s.room_ambilight_facing), 0, 1);
    s.room_ambilight_facing_display_id = get_i(j, "room_ambilight_facing_display_id", s.room_ambilight_facing_display_id);
    s.room_ambilight_six_view_size = nearest_of(get_i(j, "room_ambilight_six_view_size", s.room_ambilight_six_view_size),
                                                {32, 64, 96, 128, 192, 256, 384, 512, 768, 1024, 1536, 2048});
    s.room_ambilight_six_view_read = nearest_of(get_i(j, "room_ambilight_six_view_read", s.room_ambilight_six_view_read),
                                                {64, 128, 256, 512, 1024});
    s.room_ambilight_colour_boost = std::clamp(get_f(j, "room_ambilight_colour_boost", s.room_ambilight_colour_boost),
                                               0.0f, 1.0f);
    s.room_ambilight_real_distance = std::clamp(get_f(j, "room_ambilight_real_distance", s.room_ambilight_real_distance),
                                                0.0f, 1.0f);
    s.damage_flash_strength = get_f(j, "damage_flash_strength", s.damage_flash_strength);
    s.health_per_heart_strip = get_bool(j, "health_per_heart_strip", s.health_per_heart_strip);
    s.health_per_heart_indexed = get_bool(j, "health_per_heart_indexed", s.health_per_heart_indexed);
    s.health_leds_per_heart = get_i(j, "health_leds_per_heart", s.health_leds_per_heart);
    s.health_strip_axis = get_i(j, "health_strip_axis", s.health_strip_axis);
    s.health_strip_invert = get_bool(j, "health_strip_invert", s.health_strip_invert);
    s.hunger_per_strip = get_bool(j, "hunger_per_strip", s.hunger_per_strip);
    s.air_per_strip = get_bool(j, "air_per_strip", s.air_per_strip);
    s.durability_per_strip = get_bool(j, "durability_per_strip", s.durability_per_strip);
    s.hunger_mix = get_f(j, "hunger_mix", s.hunger_mix);
    s.air_mix = get_f(j, "air_mix", s.air_mix);
    s.durability_mix = get_f(j, "durability_mix", s.durability_mix);
    s.damage_directional_mix = get_f(j, "damage_directional_mix", s.damage_directional_mix);
    s.damage_dir_sharpness = get_f(j, "damage_dir_sharpness", s.damage_dir_sharpness);

    s.damage_flash_decay_s = std::clamp(s.damage_flash_decay_s, 0.10f, 0.90f);
    s.damage_flash_strength = std::clamp(s.damage_flash_strength, 0.0f, 1.0f);

    s.hunger_mix = std::clamp(s.hunger_mix, 0.0f, 1.0f);
    s.air_mix = std::clamp(s.air_mix, 0.0f, 1.0f);
    s.durability_mix = std::clamp(s.durability_mix, 0.0f, 1.0f);
    s.damage_directional_mix = std::clamp(s.damage_directional_mix, 0.0f, 1.0f);
    s.damage_dir_sharpness = std::clamp(s.damage_dir_sharpness, 0.5f, 5.0f);

    s.health_leds_per_heart = std::max(1, std::min(32, s.health_leds_per_heart));
    s.health_strip_axis = std::max(0, std::min(3, s.health_strip_axis));
}

}
