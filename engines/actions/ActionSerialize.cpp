// SPDX-License-Identifier: GPL-2.0-or-later

#include "Action.h"
#include "HexColor.h"
#include "JsonFile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <unordered_map>

namespace Action
{
template<typename E>
struct Word
{
    E           value;
    const char* text;
};

static constexpr Word<LoopMode> kLoops[] = {
    {LoopMode::Once, "once"}, {LoopMode::Forever, "forever"}, {LoopMode::WhileActive, "while_active"},
};

static constexpr Word<TargetKind> kTargetKinds[] = {
    {TargetKind::All, "all"},   {TargetKind::Device, "device"},        {TargetKind::Zone, "zone"},
    {TargetKind::Leds, "leds"}, {TargetKind::SceneZone, "scene_zone"},
};

static constexpr Word<AxisSpace> kAxisSpaces[] = {
    {AxisSpace::Device, "device"}, {AxisSpace::Room, "room"}, {AxisSpace::Sequence, "sequence"},
};

static constexpr Word<PlayBounds> kPlayBounds[] = {
    {PlayBounds::TrackLights, "track_lights"}, {PlayBounds::RoomBox, "room_box"},
};

static constexpr Word<AxisMode> kAxisModes[] = {
    {AxisMode::Preset, "preset"}, {AxisMode::Custom, "custom"},
};

static constexpr Word<ClipBlend> kBlends[] = {
    {ClipBlend::Normal, "normal"},   {ClipBlend::Add, "add"},           {ClipBlend::Screen, "screen"},
    {ClipBlend::Lighten, "lighten"}, {ClipBlend::Multiply, "multiply"}, {ClipBlend::Darken, "darken"},
};

static constexpr Word<Direction> kDirections[] = {
    {Direction::Right, "right"},     {Direction::Left, "left"}, {Direction::Up, "up"},   {Direction::Down, "down"},
    {Direction::Forward, "forward"}, {Direction::Back, "back"}, {Direction::PosX, "+x"}, {Direction::NegX, "-x"},
    {Direction::PosY, "+y"},         {Direction::NegY, "-y"},   {Direction::PosZ, "+z"}, {Direction::NegZ, "-z"},
};

template<typename E, std::size_t N>
static const char* TextOf(const Word<E> (&words)[N], E value)
{
    for(const Word<E>& word : words)
    {
        if(word.value == value)
        {
            return word.text;
        }
    }
    return words[0].text;
}

/** Leaves `out` as it is when the text is none of the words. */
template<typename E, std::size_t N>
static bool ValueOf(const Word<E> (&words)[N], const std::string& text, E* out)
{
    for(const Word<E>& word : words)
    {
        if(text == word.text)
        {
            *out = word.value;
            return true;
        }
    }
    return false;
}

static bool Fail(std::string* error, const char* why)
{
    if(error)
    {
        *error = why;
    }
    return false;
}

static std::string Text(const nlohmann::json& j, const char* key)
{
    const nlohmann::json::const_iterator it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

/** The list under `key`, or an empty one. */
static const nlohmann::json& List(const nlohmann::json& j, const char* key)
{
    static const nlohmann::json none = nlohmann::json::array();
    const nlohmann::json::const_iterator it = j.find(key);
    return it != j.end() && it->is_array() ? *it : none;
}

static float Number(const nlohmann::json& j, const char* key, float otherwise, float low, float high)
{
    return std::clamp(j.value(key, otherwise), low, high);
}

static std::string ColorToHex(RGBColor c)
{
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X",
                  RGBGetRValue(c), RGBGetGValue(c), RGBGetBValue(c));
    return buf;
}

static RGBColor Color(const nlohmann::json& j, const char* key, RGBColor otherwise)
{
    const std::string hex = Text(j, key);
    unsigned int value = 0;
    if(hex.size() != 7 || std::sscanf(hex.c_str(), "#%06x", &value) != 1)
    {
        return otherwise;
    }
    return ColorFromHexValue(value);
}

static nlohmann::json CurveToJson(const std::vector<CurvePoint>& curve)
{
    nlohmann::json list = nlohmann::json::array();
    for(const CurvePoint& p : curve)
    {
        list.push_back({{"pos", p.pos}, {"value", p.value}});
    }
    return list;
}

static std::vector<CurvePoint> CurveFromJson(const nlohmann::json& list)
{
    std::vector<CurvePoint> curve;
    for(const nlohmann::json& j : list)
    {
        curve.push_back({Number(j, "pos", 0.0f, 0.0f, 1.0f), Number(j, "value", 1.0f, 0.0f, 1.0f)});
    }
    std::stable_sort(curve.begin(), curve.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.pos < b.pos; });
    return curve;
}

static nlohmann::json ClipToJson(const Clip& clip)
{
    nlohmann::json j;
    j["effect"] = clip.effect_id.empty() ? "solid" : clip.effect_id;
    j["start_ms"] = clip.start_ms;
    j["end_ms"] = clip.end_ms;
    j["intensity"] = clip.intensity;
    j["min_intensity"] = clip.min_intensity;
    j["max_intensity"] = clip.max_intensity;
    j["color"] = ColorToHex(clip.color);
    j["color_from"] = ColorToHex(clip.color_from);
    j["color_to"] = ColorToHex(clip.color_to);
    j["direction"] = TextOf(kDirections, clip.direction);
    j["axis_space"] = TextOf(kAxisSpaces, clip.axis_space);
    j["play_bounds"] = TextOf(kPlayBounds, clip.play_bounds);
    j["axis_mode"] = TextOf(kAxisModes, clip.axis_mode);
    j["axis_yaw_deg"] = clip.axis_yaw_deg;
    j["axis_pitch_deg"] = clip.axis_pitch_deg;
    j["speed"] = clip.speed;
    j["pulse_length"] = clip.pulse_length;
    j["period_ms"] = clip.period_ms;
    j["reverse"] = clip.reverse;

    /* The rest only when it is set. */
    if(!clip.gradient.empty())
    {
        nlohmann::json stops = nlohmann::json::array();
        for(const GradientStop& stop : clip.gradient)
        {
            stops.push_back({{"pos", stop.pos}, {"color", ColorToHex(stop.color)}});
        }
        j["gradient"] = std::move(stops);
    }
    if(!clip.origin_ref.empty())
    {
        j["origin_ref"] = clip.origin_ref;
    }
    if(clip.origin_offset_x != 0.0f || clip.origin_offset_y != 0.0f || clip.origin_offset_z != 0.0f)
    {
        j["origin_offset_x"] = clip.origin_offset_x;
        j["origin_offset_y"] = clip.origin_offset_y;
        j["origin_offset_z"] = clip.origin_offset_z;
    }
    if(std::fabs(clip.effect_size - 1.0f) > 1e-4f)
    {
        j["effect_size"] = clip.effect_size;
    }
    if(clip.blend != ClipBlend::Normal)
    {
        j["blend"] = TextOf(kBlends, clip.blend);
    }
    if(clip.trail_ms > 0)
    {
        j["trail_ms"] = clip.trail_ms;
    }
    if(clip.layer > 0)
    {
        j["layer"] = clip.layer;
    }
    if(clip.flip_h)
    {
        j["flip_h"] = true;
    }
    if(clip.flip_v)
    {
        j["flip_v"] = true;
    }
    if(clip.rotate_quarters % 4 != 0)
    {
        j["rotate_quarters"] = ((clip.rotate_quarters % 4) + 4) % 4;
    }
    if(!clip.settings.empty())
    {
        j["settings"] = clip.settings;
    }
    if(!clip.media_path.empty())
    {
        j["media_path"] = clip.media_path;
    }
    if(!clip.media_text.empty())
    {
        j["media_text"] = clip.media_text;
    }
    if(clip.media_scroll)
    {
        j["media_scroll"] = true;
    }
    if(!clip.intensity_curve.empty())
    {
        j["intensity_curve"] = CurveToJson(clip.intensity_curve);
    }
    if(!clip.period_curve.empty())
    {
        j["period_curve"] = CurveToJson(clip.period_curve);
    }
    if(!clip.motion.empty())
    {
        nlohmann::json keys = nlohmann::json::array();
        for(const MotionKey& k : clip.motion)
        {
            keys.push_back({{"at", k.at}, {"offset_x", k.offset_x}, {"offset_y", k.offset_y}, {"offset_z", k.offset_z},
                            {"size", k.size}, {"yaw_deg", k.yaw_deg}, {"pitch_deg", k.pitch_deg}});
        }
        j["motion"] = std::move(keys);
        if(clip.motion_linear)
        {
            j["motion_linear"] = true;
        }
    }
    return j;
}

static Clip ClipFromJson(const nlohmann::json& j, const Target& target)
{
    Clip clip;
    clip.effect_id = j.value("effect", std::string("solid"));
    clip.start_ms = std::clamp(j.value("start_ms", 0), 0, kMaxDurationMs);
    clip.end_ms = std::max(clip.start_ms + 1, j.value("end_ms", 0));
    clip.intensity = Number(j, "intensity", 1.0f, 0.0f, 1.0f);
    clip.min_intensity = Number(j, "min_intensity", 0.15f, 0.0f, 1.0f);
    clip.max_intensity = Number(j, "max_intensity", 1.0f, 0.0f, 1.0f);
    clip.period_ms = std::max(1, j.value("period_ms", 1000));
    clip.speed = std::max(0.05f, j.value("speed", 1.0f));
    clip.pulse_length = Number(j, "pulse_length", 0.25f, 0.02f, 1.0f);
    clip.reverse = j.value("reverse", false);

    clip.color = Color(j, "color", ToRGBColor(255, 0, 0));
    clip.color_from = Color(j, "color_from", clip.color);
    clip.color_to = Color(j, "color_to", ToRGBColor(255, 255, 255));
    for(const nlohmann::json& s : List(j, "gradient"))
    {
        clip.gradient.push_back({Number(s, "pos", 0.0f, 0.0f, 1.0f), Color(s, "color", ToRGBColor(255, 0, 0))});
    }
    std::stable_sort(clip.gradient.begin(), clip.gradient.end(),
                     [](const GradientStop& a, const GradientStop& b) { return a.pos < b.pos; });
    EnsureClipGradient(&clip);

    clip.axis_space = TargetIsMultiDeviceGroup(target) ? AxisSpace::Room : AxisSpace::Device;
    clip.play_bounds = DefaultPlayBoundsFor(target);
    ValueOf(kAxisSpaces, Text(j, "axis_space"), &clip.axis_space);
    ValueOf(kPlayBounds, Text(j, "play_bounds"), &clip.play_bounds);
    ValueOf(kAxisModes, Text(j, "axis_mode"), &clip.axis_mode);
    ValueOf(kDirections, Text(j, "direction"), &clip.direction);
    clip.axis_yaw_deg = j.value("axis_yaw_deg", 0.0f);
    clip.axis_pitch_deg = j.value("axis_pitch_deg", 0.0f);

    clip.origin_ref = Text(j, "origin_ref");
    clip.origin_offset_x = Number(j, "origin_offset_x", 0.0f, -100.0f, 100.0f);
    clip.origin_offset_y = Number(j, "origin_offset_y", 0.0f, -100.0f, 100.0f);
    clip.origin_offset_z = Number(j, "origin_offset_z", 0.0f, -100.0f, 100.0f);
    clip.effect_size = Number(j, "effect_size", 1.0f, 0.05f, 2.0f);

    ValueOf(kBlends, Text(j, "blend"), &clip.blend);
    clip.trail_ms = std::clamp(j.value("trail_ms", 0), 0, kMaxTrailMs);
    clip.layer = std::clamp(j.value("layer", 0), 0, kMaxTrackLayers - 1);
    clip.flip_h = j.value("flip_h", false);
    clip.flip_v = j.value("flip_v", false);
    clip.rotate_quarters = ((j.value("rotate_quarters", 0) % 4) + 4) % 4;
    const nlohmann::json::const_iterator settings = j.find("settings");
    if(settings != j.end() && settings->is_object())
    {
        for(const auto& [key, value] : settings->items())
        {
            if(value.is_number() && clip.settings.size() < kMaxSettings)
            {
                clip.settings[key] = std::clamp(value.get<float>(), 0.0f, 100.0f);
            }
        }
    }
    clip.media_path = Text(j, "media_path");
    clip.media_text = Text(j, "media_text");
    clip.media_scroll = j.value("media_scroll", false);

    clip.intensity_curve = CurveFromJson(List(j, "intensity_curve"));
    clip.period_curve = CurveFromJson(List(j, "period_curve"));
    for(const nlohmann::json& m : List(j, "motion"))
    {
        if(clip.motion.size() >= kMaxMotionKeys)
        {
            break;
        }
        MotionKey k;
        k.at = Number(m, "at", 0.0f, 0.0f, 1.0f);
        k.offset_x = Number(m, "offset_x", 0.0f, -100.0f, 100.0f);
        k.offset_y = Number(m, "offset_y", 0.0f, -100.0f, 100.0f);
        k.offset_z = Number(m, "offset_z", 0.0f, -100.0f, 100.0f);
        k.size = Number(m, "size", 1.0f, 0.05f, 2.0f);
        k.yaw_deg = Number(m, "yaw_deg", 0.0f, -180.0f, 180.0f);
        k.pitch_deg = Number(m, "pitch_deg", 0.0f, -90.0f, 90.0f);
        clip.motion.push_back(k);
    }
    std::stable_sort(clip.motion.begin(), clip.motion.end(),
                     [](const MotionKey& a, const MotionKey& b) { return a.at < b.at; });
    clip.motion_linear = j.value("motion_linear", false);
    return clip;
}

static nlohmann::json TrackToJson(const Track& track)
{
    nlohmann::json target;
    target["kind"] = TextOf(kTargetKinds, track.target.kind);
    if(!track.target.device_name.empty())
    {
        target["device_name"] = track.target.device_name;
    }
    if(!track.target.zone_name.empty())
    {
        target["zone_name"] = track.target.zone_name;
    }
    if(!track.target.scene_zone_name.empty())
    {
        target["scene_zone_name"] = track.target.scene_zone_name;
    }
    if(track.target.flatten_leds)
    {
        target["flatten_leds"] = true;
    }
    if(track.target.room_fx)
    {
        target["room_fx"] = true;
    }
    if(!track.target.led_indices.empty())
    {
        target["led_indices"] = track.target.led_indices;
    }

    nlohmann::json j;
    j["name"] = track.name;
    j["target"] = std::move(target);
    /* Names and mutes; solo is only for listening in the editor. */
    bool said = track.layers.size() > 1;
    nlohmann::json layers = nlohmann::json::array();
    for(const TrackLayer& l : track.layers)
    {
        nlohmann::json layer = nlohmann::json::object();
        if(!l.name.empty())
        {
            layer["name"] = l.name;
        }
        if(l.muted)
        {
            layer["muted"] = true;
        }
        said = said || !layer.empty();
        layers.push_back(std::move(layer));
    }
    if(said)
    {
        j["layers"] = std::move(layers);
    }
    if(track.layers_open)
    {
        j["layers_open"] = true;
    }
    if(track.lane_height > 0)
    {
        j["lane_height"] = track.lane_height;
    }
    j["clips"] = nlohmann::json::array();
    for(const Clip& clip : track.clips)
    {
        j["clips"].push_back(ClipToJson(clip));
    }
    return j;
}

nlohmann::json ToJson(const Pack& pack)
{
    nlohmann::json j;
    j["format"] = kFormatId;
    j["version"] = kFormatVersion;
    j["id"] = pack.id;
    j["name"] = pack.name;
    j["duration_ms"] = pack.duration_ms;
    j["loop"] = TextOf(kLoops, pack.loop);
    j["priority"] = pack.priority;
    if(!pack.devices.empty())
    {
        j["devices"] = pack.devices;
    }
    for(const Marker& m : pack.markers)
    {
        nlohmann::json marker = {{"ms", m.ms}};
        if(!m.label.empty())
        {
            marker["label"] = m.label;
        }
        j["markers"].push_back(std::move(marker));
    }
    j["tracks"] = nlohmann::json::array();
    for(const Track& track : pack.tracks)
    {
        j["tracks"].push_back(TrackToJson(track));
    }
    return j;
}

/** Throws on a value of the wrong kind; FromJson turns that into an error. */
static bool ReadPack(const nlohmann::json& j, Pack* out, std::string* error)
{
    if(!j.is_object())
    {
        return Fail(error, "pack root must be an object");
    }
    if(Text(j, "format") != kFormatId)
    {
        return Fail(error, "unsupported or missing format id");
    }
    if(j.value("version", 0) != kFormatVersion)
    {
        return Fail(error, "unsupported or missing pack version");
    }

    Pack pack;
    pack.id = Text(j, "id");
    if(pack.id.empty())
    {
        return Fail(error, "pack id is required");
    }
    pack.name = j.value("name", pack.id);
    pack.duration_ms = std::clamp(j.value("duration_ms", 1000), 1, kMaxDurationMs);
    pack.priority = j.value("priority", 0);
    if(!ValueOf(kLoops, j.value("loop", std::string("once")), &pack.loop))
    {
        return Fail(error, "invalid loop mode");
    }
    for(const nlohmann::json& device : List(j, "devices"))
    {
        if(device.is_string() && !device.get_ref<const std::string&>().empty())
        {
            pack.devices.push_back(device.get<std::string>());
        }
    }
    for(const nlohmann::json& m : List(j, "markers"))
    {
        if(pack.markers.size() >= kMaxMarkers)
        {
            break;
        }
        pack.markers.push_back({std::clamp(m.value("ms", 0), 0, pack.duration_ms), Text(m, "label").substr(0, 64)});
    }
    std::stable_sort(pack.markers.begin(), pack.markers.end(),
                     [](const Marker& a, const Marker& b) { return a.ms < b.ms; });

    if(!j.contains("tracks") || !j["tracks"].is_array())
    {
        return Fail(error, "tracks must be an array");
    }
    for(const nlohmann::json& tj : j["tracks"])
    {
        Track track;
        track.name = tj.value("name", std::string("Track"));
        if(tj.contains("target"))
        {
            const nlohmann::json& target = tj["target"];
            if(!ValueOf(kTargetKinds, target.value("kind", std::string("all")), &track.target.kind))
            {
                return Fail(error, "invalid target kind");
            }
            track.target.device_name = Text(target, "device_name");
            track.target.zone_name = Text(target, "zone_name");
            track.target.scene_zone_name = Text(target, "scene_zone_name");
            track.target.flatten_leds = target.value("flatten_leds", false);
            /* Room FX only means something over the whole show. */
            track.target.room_fx = track.target.kind == TargetKind::All && target.value("room_fx", false);
            track.target.led_indices = List(target, "led_indices").get<std::vector<int>>();
        }
        for(const nlohmann::json& layer : List(tj, "layers"))
        {
            if((int)track.layers.size() >= kMaxTrackLayers)
            {
                break;
            }
            track.layers.push_back({Text(layer, "name").substr(0, 64), layer.value("muted", false)});
        }
        track.layers_open = tj.value("layers_open", false);
        const int lane_height = tj.value("lane_height", 0);
        track.lane_height = lane_height > 0 ? std::clamp(lane_height, 14, 120) : 0;

        if(!tj.contains("clips") || !tj["clips"].is_array())
        {
            return Fail(error, "track clips must be an array");
        }
        for(const nlohmann::json& clip : tj["clips"])
        {
            track.clips.push_back(ClipFromJson(clip, track.target));
        }
        pack.tracks.push_back(std::move(track));
    }
    *out = std::move(pack);
    return true;
}

bool FromJson(const nlohmann::json& j, Pack* out, std::string* error)
{
    try
    {
        return ReadPack(j, out, error);
    }
    catch(const nlohmann::json::exception& ex)
    {
        return Fail(error, ex.what());
    }
}

/* Packs that were read, good for as long as the file stays the same. Every Movie Sync cue and every
   trigger event loads its pack, and to find one by its id the whole folder is loaded. */
struct ParsedPack
{
    filesystem::file_time_type modified;
    std::uintmax_t             size = 0;
    Pack                       pack;
};

static std::mutex g_parsed_packs_mu;
static std::unordered_map<std::string, ParsedPack> g_parsed_packs;
static constexpr std::size_t kMaxParsedPacks = 512;

bool LoadFromFile(const filesystem::path& path, Pack* out, std::string* error)
{
    std::error_code time_ec;
    std::error_code size_ec;
    ParsedPack read;
    read.modified = filesystem::last_write_time(path, time_ec);
    read.size = filesystem::file_size(path, size_ec);
    const std::string key = path.u8string();
    {
        std::lock_guard<std::mutex> lock(g_parsed_packs_mu);
        const std::unordered_map<std::string, ParsedPack>::const_iterator known = g_parsed_packs.find(key);
        if(known != g_parsed_packs.end() && !time_ec && !size_ec
           && known->second.modified == read.modified && known->second.size == read.size)
        {
            *out = known->second.pack;
            return true;
        }
    }

    nlohmann::json j;
    if(!JsonFile::Read(path, &j, error) || !FromJson(j, &read.pack, error))
    {
        return false;
    }
    *out = read.pack;
    if(!time_ec && !size_ec)
    {
        std::lock_guard<std::mutex> lock(g_parsed_packs_mu);
        if(g_parsed_packs.size() >= kMaxParsedPacks)
        {
            g_parsed_packs.clear();
        }
        g_parsed_packs[key] = std::move(read);
    }
    return true;
}

bool SaveToFile(const filesystem::path& path, const Pack& pack, std::string* error)
{
    return JsonFile::Write(path, ToJson(pack), error);
}

} // namespace Action
