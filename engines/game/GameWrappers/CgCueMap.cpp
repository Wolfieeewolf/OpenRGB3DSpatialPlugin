// SPDX-License-Identifier: GPL-2.0-or-later

#include "CgCueMap.h"
#include "Game/GameLightingFormat.h"
#include "PluginLog.h"

#include <nlohmann/json.hpp>

#include <QDir>
#include <QFile>
#include <QString>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <map>
#include <mutex>
#include <vector>

namespace CgCueMap
{
namespace
{

enum class Anim : std::uint8_t
{
    Solid = 0,
    Breathe,
    Pulse,
    Flash,
    Sweep,
    Sparkle
};

enum class Zone : std::uint8_t
{
    All = 0,
    Edges,
    Bar,
    Center
};

struct Rgb8
{
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
};

struct CueDef
{
    Anim animation = Anim::Solid;
    Zone zones = Zone::All;
    bool loop = true;
    float brightness = 1.f;
    int duration_ms = 1500;
    std::vector<Rgb8> palette;
};

using GameMap = std::map<std::string, CueDef>; /* by the cue's name */

} // namespace

constexpr qint64 kMaxCueMapBytes = 256 * 1024;
/** A look repeats no faster than this, whatever its file says: slow enough never to flicker. */
constexpr float kShortestLoopSec = 1.0f;

static std::mutex g_mu;
static std::map<std::string, GameMap> g_maps; /* empty for a game without a file */

static Anim ParseAnim(const std::string& s)
{
    if(s == "breathe")
        return Anim::Breathe;
    if(s == "pulse" || s == "strobe") /* nothing strobes here: that can bring on a seizure */
        return Anim::Pulse;
    if(s == "flash")
        return Anim::Flash;
    if(s == "sweep")
        return Anim::Sweep;
    if(s == "sparkle")
        return Anim::Sparkle;
    return Anim::Solid;
}

static Zone ParseZone(const std::string& s)
{
    if(s == "edges")
        return Zone::Edges;
    if(s == "bar")
        return Zone::Bar;
    if(s == "center")
        return Zone::Center;
    return Zone::All;
}

static Rgb8 ParseRgb(const nlohmann::json& arr)
{
    Rgb8 c;
    c.r = static_cast<std::uint8_t>(std::clamp(arr.at(0).get<int>(), 0, 255));
    c.g = static_cast<std::uint8_t>(std::clamp(arr.at(1).get<int>(), 0, 255));
    c.b = static_cast<std::uint8_t>(std::clamp(arr.at(2).get<int>(), 0, 255));
    return c;
}

static GameMap ParseGameMap(const nlohmann::json& root)
{
    constexpr std::size_t kMaxCues = 128;
    constexpr std::size_t kMaxColours = 8;
    GameMap map;
    const nlohmann::json& cues = root.at("cues");
    for(nlohmann::json::const_iterator it = cues.begin(); it != cues.end() && map.size() < kMaxCues; ++it)
    {
        const nlohmann::json& j = it.value();
        CueDef def;
        def.animation = ParseAnim(j.value("animation", std::string("solid")));
        def.zones = ParseZone(j.value("zones", std::string("all")));
        def.loop = j.value("loop", true);
        def.brightness = std::clamp(j.value("brightness", 1.0f), 0.0f, 1.5f);
        def.duration_ms = std::clamp(j.value("duration_ms", 1500), 50, 60000);
        for(const nlohmann::json& colour : j.at("palette"))
        {
            if(def.palette.size() < kMaxColours)
            {
                def.palette.push_back(ParseRgb(colour));
            }
        }
        if(!def.palette.empty())
        {
            map[it.key()] = std::move(def);
        }
    }
    return map;
}

/** Empty when the file is not there or not right. */
static GameMap LoadFile(const QString& path)
{
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly) || file.size() > kMaxCueMapBytes)
    {
        return {};
    }
    const QByteArray bytes = file.readAll();
    try
    {
        return ParseGameMap(nlohmann::json::parse(bytes.constData(), bytes.constData() + bytes.size()));
    }
    catch(const std::exception& e)
    {
        LOG_WARNING("[3DSpatial] Could not read %s: %s", qUtf8Printable(path), e.what());
        return {};
    }
}

static const GameMap& MapFor(const std::string& key)
{
    std::lock_guard<std::mutex> lock(g_mu);
    const std::map<std::string, GameMap>::const_iterator known = g_maps.find(key);
    if(known != g_maps.end())
    {
        return known->second;
    }
    const QString file = QString::fromStdString(key) + QStringLiteral(".json");
    const QString own_files = QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"));
    GameMap map;
    if(!own_files.isEmpty())
    {
        map = LoadFile(own_files + QStringLiteral("/OpenRGB/cg_cue_maps/") + file);
    }
    if(map.empty())
    {
        map = LoadFile(QStringLiteral(":/game_wrappers/cg_cue_maps/") + file);
    }
    return g_maps.emplace(key, std::move(map)).first->second;
}

static void LerpRgb(const Rgb8& a, const Rgb8& b, float t, float& r, float& g, float& b_out)
{
    t = std::clamp(t, 0.f, 1.f);
    r = (a.r + (b.r - a.r) * t) / 255.f;
    g = (a.g + (b.g - a.g) * t) / 255.f;
    b_out = (a.b + (b.b - a.b) * t) / 255.f;
}

/** The palette from start to end, or round and round for a look that repeats. */
static void PaletteAt(const CueDef& def, float t01, float (&rgb)[3])
{
    const int count = (int)def.palette.size();
    const float along = std::clamp(t01, 0.f, 1.f) * (float)(def.loop ? count : count - 1);
    const int i = (int)along;
    LerpRgb(def.palette[(size_t)(i % count)], def.palette[(size_t)(def.loop ? (i + 1) % count : std::min(i + 1, count - 1))],
            along - (float)i, rgb[0], rgb[1], rgb[2]);
}

static float Phase01(const CueDef& def, float age_sec, float time_sec)
{
    const float dur = std::max(0.05f, def.duration_ms / 1000.f);
    if(def.loop)
    {
        const float slow = std::max(dur, kShortestLoopSec);
        return std::fmod(std::max(0.f, time_sec), slow) / slow;
    }
    return std::clamp(age_sec / dur, 0.f, 1.f);
}

/** Up in a blink, held a moment, then away. */
static float FlashEnvelope(float age_sec, float duration_sec, float hold)
{
    const float t = std::clamp(age_sec / duration_sec, 0.f, 1.f);
    const float rise = std::clamp(age_sec / 0.08f, 0.f, 1.f);
    return rise * std::clamp(1.f - (t - hold) / (1.f - hold), 0.f, 1.f);
}

static float AnimEnvelope(const CueDef& def, float phase, float age_sec)
{
    switch(def.animation)
    {
        case Anim::Breathe:
            return 0.55f + 0.45f * (0.5f + 0.5f * std::sin(phase * 6.2831853f));
        case Anim::Pulse:
            return 0.35f + 0.65f * (1.f - std::fabs(phase * 2.f - 1.f));
        case Anim::Flash:
            return FlashEnvelope(age_sec, std::max(0.05f, def.duration_ms / 1000.f), 0.12f);
        case Anim::Sparkle:
            return 0.85f;
        case Anim::Solid:
        case Anim::Sweep:
            break;
    }
    return 1.f;
}

static void HashPalette(const std::string& name, std::uint8_t priority, float& r, float& g, float& b)
{
    unsigned h = 2166136261u;
    for(unsigned char c : name)
        h = (h ^ c) * 16777619u;
    r = ((h >> 0) & 0xFF) / 255.f;
    g = ((h >> 8) & 0xFF) / 255.f;
    b = ((h >> 16) & 0xFF) / 255.f;
    const float bri = 0.35f + 0.65f * (priority / 255.f);
    r *= bri;
    g *= bri;
    b *= bri;
}

static std::string NormalizeGameKey(const std::string& game_or_path)
{
    std::string s = game_or_path;
    const std::size_t slash = s.find_last_of("/\\");
    if(slash != std::string::npos)
        s = s.substr(slash + 1);
    const std::size_t dot = s.find_last_of('.');
    if(dot != std::string::npos && s.size() - dot <= 5)
        s = s.substr(0, dot);
    std::string out;
    out.reserve(s.size());
    for(unsigned char c : s)
    {
        if(std::isalnum(c))
            out.push_back(static_cast<char>(std::tolower(c)));
    }
    if(out.find("chernobyl") != std::string::npos)
        return "chernobylite";
    return out;
}

static void ApplyDef(const CueDef& def, float age_sec, float time_sec, Look& out)
{
    const float phase = Phase01(def, age_sec, time_sec);
    PaletteAt(def, phase, out.rgb);
    out.strength = AnimEnvelope(def, phase, age_sec) * def.brightness;
    out.zone = static_cast<int>(def.zones);
    out.sweeping = def.animation == Anim::Sweep;
    out.sweep = def.loop ? 1.f - std::fabs(phase * 2.f - 1.f) : phase; /* there and back */
    if(def.animation == Anim::Sparkle)
    {
        out.sparkle_clock = std::fmod(std::max(0.f, time_sec) * 3.f, 4096.f);
    }
}

/** The cue's own look, or null. */
static const CueDef* FindDef(const GameMap& map, const std::string& name)
{
    const GameMap::const_iterator it = map.find(name);
    return it != map.end() ? &it->second : nullptr;
}

/** What goes on in the game once the winner's moment is over. */
static const CueDef* FindStateDef(const GameMap& map, const GameLightingBridge::SemanticCueSample& cue)
{
    const GameLightingBridge::SemanticCueSample::Active* best = nullptr;
    for(const GameLightingBridge::SemanticCueSample::Active& a : cue.actives)
    {
        if(a.kind == static_cast<std::uint8_t>(GameLightingFormat::SemanticCueKind::State) && a.name != cue.winner
           && (!best || a.priority > best->priority))
        {
            best = &a;
        }
    }
    return best ? FindDef(map, best->name) : nullptr;
}

bool Evaluate(const GameLightingBridge::LightingSnapshot& snap, float age_sec, float time_sec, Look& out)
{
    out = Look{};
    const GameLightingBridge::SemanticCueSample& cue = snap.semantic_cue;
    if(!cue.present || cue.winner.empty())
    {
        return false;
    }

    const GameMap& map = MapFor(NormalizeGameKey(cue.game.empty() ? snap.source : cue.game));
    const CueDef* const def = FindDef(map, cue.winner);
    const float over_sec = def && !def->loop ? age_sec - def->duration_ms / 1000.f : 0.f;
    if(def && over_sec <= 0.f)
    {
        ApplyDef(*def, age_sec, time_sec, out);
        return true;
    }
    if(const CueDef* const state = def ? FindStateDef(map, cue) : nullptr)
    {
        ApplyDef(*state, 0.f, time_sec, out);
        out.strength *= std::clamp(over_sec / 0.4f, 0.f, 1.f); /* it comes back softly */
        return true;
    }

    if(cue.has_wash)
    {
        out.rgb[0] = cue.wash_r / 255.f;
        out.rgb[1] = cue.wash_g / 255.f;
        out.rgb[2] = cue.wash_b / 255.f;
    }
    else
    {
        HashPalette(cue.winner, cue.winner_priority, out.rgb[0], out.rgb[1], out.rgb[2]);
    }
    if(cue.winner_kind == static_cast<std::uint8_t>(GameLightingFormat::SemanticCueKind::Event))
    {
        out.strength = FlashEnvelope(age_sec, 1.2f, 0.15f);
    }
    return true;
}

} // namespace CgCueMap
