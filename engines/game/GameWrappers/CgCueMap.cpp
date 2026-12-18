// SPDX-License-Identifier: GPL-2.0-or-later

#include "CgCueMap.h"
#include "Game/GameLightingFormat.h"

#include <nlohmann/json.hpp>

#include <QDir>
#include <QFile>
#include <QStandardPaths>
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
    Strobe,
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

std::mutex g_mu;
std::map<std::string, GameMap> g_maps;
std::map<std::string, bool> g_tried; /* key → attempted load (avoid re-hitting disk) */

Anim ParseAnim(const std::string& s)
{
    if(s == "breathe")
        return Anim::Breathe;
    if(s == "pulse")
        return Anim::Pulse;
    if(s == "flash")
        return Anim::Flash;
    if(s == "strobe")
        return Anim::Strobe;
    if(s == "sweep")
        return Anim::Sweep;
    if(s == "sparkle")
        return Anim::Sparkle;
    return Anim::Solid;
}

Zone ParseZone(const std::string& s)
{
    if(s == "edges")
        return Zone::Edges;
    if(s == "bar")
        return Zone::Bar;
    if(s == "center")
        return Zone::Center;
    return Zone::All;
}

Rgb8 ParseRgb(const nlohmann::json& arr)
{
    Rgb8 c;
    if(!arr.is_array() || arr.size() < 3)
        return c;
    c.r = static_cast<std::uint8_t>(std::clamp(arr[0].get<int>(), 0, 255));
    c.g = static_cast<std::uint8_t>(std::clamp(arr[1].get<int>(), 0, 255));
    c.b = static_cast<std::uint8_t>(std::clamp(arr[2].get<int>(), 0, 255));
    return c;
}

bool ParseGameJson(const nlohmann::json& root, GameMap& out)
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
    for(auto it = cues->begin(); it != cues->end() && out.cues.size() < kMaxCues; ++it)
    {
        if(!it.value().is_object() || it.key().empty() || it.key().size() > 64)
            continue;
        const nlohmann::json& j = it.value();
        CueDef def;
        def.animation = ParseAnim(j.value("animation", std::string("solid")));
        def.zones = ParseZone(j.value("zones", std::string("all")));
        def.loop = j.value("loop", true);
        def.brightness = std::clamp(j.value("brightness", 1.0), 0.0, 1.5);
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

bool LoadJsonText(const QByteArray& bytes, GameMap& out)
{
    try
    {
        const nlohmann::json root = nlohmann::json::parse(bytes.constData(),
                                                          bytes.constData() + bytes.size(),
                                                          nullptr,
                                                          false);
        if(root.is_discarded())
            return false;
        return ParseGameJson(root, out);
    }
    catch(...)
    {
        return false;
    }
}

bool LoadFile(const QString& path, GameMap& out)
{
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly))
        return false;
    return LoadJsonText(f.readAll(), out);
}

QStringList CandidatePaths(const std::string& key)
{
    QStringList paths;
    const QString file = QString::fromStdString(key) + QStringLiteral(".json");

    const QString local_appdata = QDir::fromNativeSeparators(
        QString::fromLocal8Bit(qgetenv("LOCALAPPDATA")));
    if(!local_appdata.isEmpty())
    {
        paths << (local_appdata + QStringLiteral("/OpenRGB/cg_cue_maps/") + file);
        paths << (local_appdata + QStringLiteral("/OpenRGB/game_wrappers/cg_cue_maps/") + file);
    }

    const QString generic =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
        QStringLiteral("/OpenRGB/cg_cue_maps/") + file;
    paths << generic;

    paths << (QStringLiteral(":/game_wrappers/cg_cue_maps/") + file);
    return paths;
}

const GameMap* EnsureMap(const std::string& key)
{
    if(key.empty())
        return nullptr;

    std::lock_guard<std::mutex> lock(g_mu);
    const auto have = g_maps.find(key);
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
            auto [it, ok] = g_maps.emplace(key, std::move(map));
            (void)ok;
            return &it->second;
        }
    }
    return nullptr;
}

void LerpRgb(const Rgb8& a, const Rgb8& b, float t, float& r, float& g, float& b_out)
{
    t = std::clamp(t, 0.f, 1.f);
    r = (a.r + (b.r - a.r) * t) / 255.f;
    g = (a.g + (b.g - a.g) * t) / 255.f;
    b_out = (a.b + (b.b - a.b) * t) / 255.f;
}

void PaletteAt(const CueDef& def, float t01, float& r, float& g, float& b)
{
    if(def.palette.empty())
    {
        r = g = b = 0.f;
        return;
    }
    if(def.palette.size() == 1)
    {
        r = def.palette[0].r / 255.f;
        g = def.palette[0].g / 255.f;
        b = def.palette[0].b / 255.f;
        return;
    }
    const float scaled = std::clamp(t01, 0.f, 1.f) * (float)(def.palette.size() - 1);
    const int i0 = (int)scaled;
    const int i1 = std::min(i0 + 1, (int)def.palette.size() - 1);
    LerpRgb(def.palette[(size_t)i0], def.palette[(size_t)i1], scaled - (float)i0, r, g, b);
}

float Phase01(const CueDef& def, float age_sec, float time_sec)
{
    const float dur = std::max(0.05f, def.duration_ms / 1000.f);
    if(def.loop)
    {
        const float t = std::fmod(std::max(0.f, time_sec), dur) / dur;
        return t < 0.f ? t + 1.f : t;
    }
    return std::clamp(age_sec / dur, 0.f, 1.f);
}

float AnimEnvelope(Anim anim, float phase, float age_sec, float duration_ms)
{
    switch(anim)
    {
        case Anim::Solid:
            return 1.f;
        case Anim::Breathe:
            return 0.55f + 0.45f * (0.5f + 0.5f * std::sin(phase * 6.2831853f));
        case Anim::Pulse:
        {
            const float x = phase < 0.5f ? phase * 2.f : (1.f - phase) * 2.f;
            return 0.35f + 0.65f * x;
        }
        case Anim::Flash:
        {
            const float dur = std::max(0.05f, duration_ms / 1000.f);
            const float t = std::clamp(age_sec / dur, 0.f, 1.f);
            if(t < 0.12f)
                return 1.f;
            return std::max(0.f, 1.f - (t - 0.12f) / 0.88f);
        }
        case Anim::Strobe:
            return (phase < 0.45f) ? 1.f : 0.15f;
        case Anim::Sweep:
            return 1.f;
        case Anim::Sparkle:
            return 0.7f + 0.3f * phase;
    }
    return 1.f;
}

float ZoneWeight(Zone z, float x01, float y01, float z01, Anim anim, float phase)
{
    const float cx = x01 - 0.5f;
    const float cy = y01 - 0.5f;
    const float cz = z01 - 0.5f;
    switch(z)
    {
        case Zone::All:
            if(anim == Anim::Sweep)
            {
                const float band = std::fabs(x01 - phase);
                return std::clamp(1.f - band * 2.5f, 0.15f, 1.f);
            }
            return 1.f;
        case Zone::Edges:
        {
            /* 1 at rim, 0 at centre (XZ). */
            const float near_x = 1.f - std::min(x01, 1.f - x01) * 2.f;
            const float near_z = 1.f - std::min(z01, 1.f - z01) * 2.f;
            return std::clamp(std::max(near_x, near_z), 0.12f, 1.f);
        }
        case Zone::Bar:
        {
            const float d = std::fabs(y01 - 0.5f);
            return std::clamp(1.f - d * 3.5f, 0.1f, 1.f);
        }
        case Zone::Center:
        {
            const float d = std::sqrt(cx * cx + cy * cy + cz * cz);
            return std::clamp(1.f - d * 2.2f, 0.08f, 1.f);
        }
    }
    return 1.f;
}

void HashPalette(const std::string& name, std::uint8_t priority, float& r, float& g, float& b)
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

float SparkleMod(float x01, float y01, float z01, float time_sec)
{
    const unsigned hx = (unsigned)std::lround(x01 * 97.f) * 374761393u;
    const unsigned hy = (unsigned)std::lround(y01 * 97.f) * 668265263u;
    const unsigned hz = (unsigned)std::lround(z01 * 97.f) * 1274126177u;
    const unsigned ht = (unsigned)std::lround(time_sec * 12.f) * 2246822519u;
    const unsigned h = hx ^ hy ^ hz ^ ht;
    return 0.35f + ((h >> 9) & 0xFF) / 255.f * 0.65f;
}

} // namespace

std::string NormalizeGameKey(const std::string& game_or_path)
{
    std::string s = game_or_path;
    /* basename */
    const auto slash = s.find_last_of("/\\");
    if(slash != std::string::npos)
        s = s.substr(slash + 1);
    /* strip extension */
    const auto dot = s.find_last_of('.');
    if(dot != std::string::npos && s.size() - dot <= 5)
        s = s.substr(0, dot);
    std::string out;
    out.reserve(s.size());
    for(unsigned char c : s)
    {
        if(std::isalnum(c))
            out.push_back(static_cast<char>(std::tolower(c)));
    }
    /* Chernobylite shipping exe → same map as SetGame "Chernobylite". */
    if(out.find("chernobyl") != std::string::npos)
        return "chernobylite";
    return out;
}

void ClearCache()
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_maps.clear();
    g_tried.clear();
}

bool Evaluate(const GameLightingBridge::LightingSnapshot& snap,
              float age_sec,
              float time_sec,
              float x01,
              float y01,
              float z01,
              Sample& out)
{
    out = Sample{};
    if(!snap.semantic_cue.present)
        return false;

    const auto& cue = snap.semantic_cue;
    if(cue.winner.empty())
        return false;

    const std::string game_key = NormalizeGameKey(cue.game.empty() ? snap.source : cue.game);
    const GameMap* map = EnsureMap(game_key);

    float r = 0.f;
    float g = 0.f;
    float b = 0.f;
    float envelope = 1.f;
    float zone = 1.f;
    float brightness = 1.f;

    auto apply_def = [&](const CueDef& def, float use_age) {
        const float phase = Phase01(def, use_age, time_sec);
        PaletteAt(def, phase, r, g, b);
        envelope = AnimEnvelope(def.animation, phase, use_age, (float)def.duration_ms);
        zone = ZoneWeight(def.zones, x01, y01, z01, def.animation, phase);
        if(def.animation == Anim::Sparkle)
            envelope *= SparkleMod(x01, y01, z01, time_sec);
        brightness = def.brightness;
        out.from_map = true;
    };

    if(map)
    {
        const auto it = map->cues.find(cue.winner);
        if(it != map->cues.end())
        {
            const CueDef& def = it->second;
            const bool expired = !def.loop && age_sec > def.duration_ms / 1000.f;
            if(!expired)
            {
                apply_def(def, age_sec);
            }
            else
            {
                /* One-shot finished — fall back to highest-priority active state look. */
                const GameLightingBridge::SemanticCueSample::Active* best_state = nullptr;
                for(const auto& a : cue.actives)
                {
                    if(a.kind != static_cast<std::uint8_t>(GameLightingFormat::SemanticCueKind::State))
                        continue;
                    if(a.name == cue.winner)
                        continue;
                    if(!best_state || a.priority > best_state->priority)
                        best_state = &a;
                }
                if(best_state)
                {
                    const auto sit = map->cues.find(best_state->name);
                    if(sit != map->cues.end())
                        apply_def(sit->second, time_sec);
                }
            }
        }
    }

    if(!out.from_map)
    {
        if(cue.has_wash)
        {
            r = cue.wash_r / 255.f;
            g = cue.wash_g / 255.f;
            b = cue.wash_b / 255.f;
        }
        else
        {
            HashPalette(cue.winner, cue.winner_priority, r, g, b);
        }
        /* Mild pulse for unmapped events so they do not sit dead-flat. */
        if(cue.winner_kind == static_cast<std::uint8_t>(GameLightingFormat::SemanticCueKind::Event))
        {
            const float t = std::clamp(age_sec / 1.2f, 0.f, 1.f);
            envelope = (t < 0.15f) ? 1.f : std::max(0.f, 1.f - (t - 0.15f) / 0.85f);
        }
    }

    const float k = std::clamp(envelope * zone * brightness, 0.f, 1.5f);
    out.r = std::clamp(r * k, 0.f, 1.f);
    out.g = std::clamp(g * k, 0.f, 1.f);
    out.b = std::clamp(b * k, 0.f, 1.f);
    return true;
}

} // namespace CgCueMap
