// SPDX-License-Identifier: GPL-2.0-or-later

#include "CgCueMap.h"
#include "Game/GameLightingFormat.h"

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

struct GameMap
{
    std::string key;
    std::map<std::string, CueDef> cues;
};

} // namespace

constexpr qint64 kMaxCueMapBytes = 256 * 1024;
/** A look repeats no faster than this, whatever its file says: slow enough never to flicker. */
constexpr float kShortestLoopSec = 1.0f;

static std::mutex g_mu;
static std::map<std::string, GameMap> g_maps;
static std::map<std::string, bool> g_tried;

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
    if(!arr.is_array() || arr.size() < 3)
        return c;
    c.r = static_cast<std::uint8_t>(std::clamp(arr[0].get<int>(), 0, 255));
    c.g = static_cast<std::uint8_t>(std::clamp(arr[1].get<int>(), 0, 255));
    c.b = static_cast<std::uint8_t>(std::clamp(arr[2].get<int>(), 0, 255));
    return c;
}

static bool ParseGameJson(const nlohmann::json& root, GameMap& out)
{
    if(!root.is_object())
        return false;
    out.cues.clear();
    const nlohmann::json* cues = nullptr;
    if(root.contains("cues") && root["cues"].is_object())
        cues = &root["cues"];
    else
        return false;

    constexpr std::size_t kMaxCues = 128;
    for(nlohmann::json::const_iterator it = cues->begin();
        it != cues->end() && out.cues.size() < kMaxCues;
        ++it)
    {
        if(!it.value().is_object() || it.key().empty() || it.key().size() > 64)
            continue;
        const nlohmann::json& j = it.value();
        CueDef def;
        def.animation = ParseAnim(j.value("animation", std::string("solid")));
        def.zones = ParseZone(j.value("zones", std::string("all")));
        def.loop = j.value("loop", true);
        def.brightness = static_cast<float>(std::clamp(j.value("brightness", 1.0), 0.0, 1.5));
        def.duration_ms = std::clamp(j.value("duration_ms", 1500), 50, 60000);
        if(j.contains("palette") && j["palette"].is_array())
        {
            for(const nlohmann::json& entry : j["palette"])
            {
                if(def.palette.size() >= 8)
                    break;
                def.palette.push_back(ParseRgb(entry));
            }
        }
        if(def.palette.empty())
            continue;
        out.cues[it.key()] = std::move(def);
    }
    return !out.cues.empty();
}

static bool LoadJsonText(const QByteArray& bytes, GameMap& out)
{
    const nlohmann::json root = nlohmann::json::parse(bytes.constData(),
                                                      bytes.constData() + bytes.size(),
                                                      nullptr,
                                                      false);
    if(root.is_discarded())
        return false;
    return ParseGameJson(root, out);
}

static bool LoadFile(const QString& path, GameMap& out)
{
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly))
        return false;
    if(f.size() < 0 || f.size() > kMaxCueMapBytes)
        return false;
    const QByteArray bytes = f.read(kMaxCueMapBytes + 1);
    if(bytes.size() > kMaxCueMapBytes)
        return false;
    return LoadJsonText(bytes, out);
}

static QStringList CandidatePaths(const std::string& key)
{
    QStringList paths;
    const QString file = QString::fromStdString(key) + QStringLiteral(".json");

    const QString local_appdata = QDir::fromNativeSeparators(
        QString::fromLocal8Bit(qgetenv("LOCALAPPDATA")));
    if(!local_appdata.isEmpty())
        paths << (local_appdata + QStringLiteral("/OpenRGB/cg_cue_maps/") + file);

    paths << (QStringLiteral(":/game_wrappers/cg_cue_maps/") + file);
    return paths;
}

const GameMap* EnsureMap(const std::string& key)
{
    if(key.empty())
        return nullptr;

    std::lock_guard<std::mutex> lock(g_mu);
    const std::map<std::string, GameMap>::iterator have = g_maps.find(key);
    if(have != g_maps.end())
        return &have->second;
    if(g_tried.count(key))
        return nullptr;
    g_tried[key] = true;

    GameMap map;
    map.key = key;
    for(const QString& path : CandidatePaths(key))
    {
        if(LoadFile(path, map))
        {
            const std::pair<std::map<std::string, GameMap>::iterator, bool> inserted =
                g_maps.emplace(key, std::move(map));
            return &inserted.first->second;
        }
    }
    return nullptr;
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
static const CueDef* FindDef(const GameMap* map, const std::string& name)
{
    if(!map)
    {
        return nullptr;
    }
    const std::map<std::string, CueDef>::const_iterator it = map->cues.find(name);
    return it != map->cues.end() ? &it->second : nullptr;
}

/** What goes on in the game once the winner's moment is over. */
static const CueDef* FindStateDef(const GameMap* map, const GameLightingBridge::SemanticCueSample& cue)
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

    const GameMap* const map = EnsureMap(NormalizeGameKey(cue.game.empty() ? snap.source : cue.game));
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
