// SPDX-License-Identifier: GPL-2.0-or-later
/* How game events feel: fans, rumble and light accents. Knows nothing about any one
 * game; the game says what happened (ambx_feel.h) and this plays it. */
#include "ambx_feel.h"

#include "ambx_standard_fx.h"

#include <windows.h>

#include "../../common/gw_capture_log.h"
#include "../cube/ambx_waveform.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace AmbxFeel
{
namespace
{

/* ================================================================ effects */

/* Cells are the amBX compass: NW N NE / W C E / SW S SE (bits 0..8). */
constexpr std::uint16_t kAll = 0x1FF;

enum class Part : std::uint8_t
{
    Fan,
    Rumble,
    Light,
};

struct FxPart
{
    Part kind = Part::Fan;
    std::uint16_t cells = kAll;
    float level = 0.f;
    std::uint32_t colour = 0; /* Light: COLORREF 0x00BBGGRR */
    std::uint8_t wave = 0;    /* Rumble: AmbxWave id */
    float speed = 0.f;        /* Rumble */
    std::uint32_t at_ms = 0;  /* starts this long after the event */
    std::uint32_t attack_ms = 0, hold_ms = 0, release_ms = 0;
    bool sustain = false;       /* held until the def's stop event */
    bool from_movement = false; /* Fan: air of the player's own speed */
};

struct FxDef
{
    std::string ev;
    std::string stop; /* event that releases it, or empty */
    std::vector<FxPart> parts;
};

/* Cues of a timed scene: rumble left / right and fan, against its own clock. */
struct SceneKey
{
    float at, left, right, fan;
};
/* An event that starts at a moment of the scene (a blast). */
struct ScenePlay
{
    float at;
    std::string ev;
};
struct Scene
{
    std::string name;
    std::vector<SceneKey> keys;
    std::vector<ScenePlay> plays;
};

/* Standard effects and the kit's. Never changed once published: voices point into it. */
struct FxSet
{
    std::vector<FxDef> defs;
    std::vector<Scene> scenes;
};
std::atomic<const FxSet*> g_fx{nullptr};

/* ---- the text format (explained in kits/moha/moha.fx) */

std::vector<std::string> Words(const std::string& s)
{
    std::vector<std::string> out;
    std::size_t i = 0;
    while(i < s.size())
    {
        while(i < s.size() && std::strchr(" \t\r", s[i]))
            ++i;
        const std::size_t from = i;
        while(i < s.size() && !std::strchr(" \t\r", s[i]))
            ++i;
        if(i > from)
            out.push_back(s.substr(from, i - from));
    }
    return out;
}

bool Number(const std::string& s, float lo, float hi, float* out)
{
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if(s.empty() || *end || !(v >= lo && v <= hi))
        return false;
    *out = v;
    return true;
}

/** key=value, or false. */
bool Pair(const std::string& w, std::string* key, std::string* value)
{
    const std::size_t eq = w.find('=');
    if(eq == std::string::npos)
        return false;
    *key = w.substr(0, eq);
    *value = w.substr(eq + 1);
    return true;
}

bool Cells(const std::string& s, std::uint16_t* out)
{
    static const struct { const char* name; std::uint16_t bits; } k[] = {
        {"all", kAll}, {"front", 0x007}, {"sides", 0x028}, {"back", 0x1C0}, {"left", 0x049}, {"right", 0x124},
        {"nw", 1}, {"n", 2}, {"ne", 4}, {"w", 8}, {"c", 16}, {"e", 32}, {"sw", 64}, {"s", 128}, {"se", 256}};
    std::uint16_t bits = 0;
    std::size_t i = 0;
    while(i <= s.size())
    {
        const std::size_t comma = s.find(',', i) == std::string::npos ? s.size() : s.find(',', i);
        const std::string one = s.substr(i, comma - i);
        bool known = false;
        for(const auto& c : k)
            if(one == c.name)
                bits |= c.bits, known = true;
        if(!known)
            return false;
        i = comma + 1;
    }
    *out = bits;
    return true;
}

/** "fan 0.5 ...", "rumble shot 0.85 ...", "light #ffc860 0.7 ..." */
bool ParsePart(const std::vector<std::string>& w, bool sustain, FxPart* p)
{
    std::size_t i = 1;
    if(w[0] == "fan")
        p->kind = Part::Fan;
    else if(w[0] == "rumble" && w.size() > 2)
    {
        p->kind = Part::Rumble;
        const AmbxWave::Id wave = AmbxWave::FromName(w[i++].c_str());
        if(wave == AmbxWave::Other || wave == AmbxWave::None)
            return false;
        p->wave = (std::uint8_t)wave;
        p->speed = 0.3f;
    }
    else if(w[0] == "light" && w.size() > 2 && w[1].size() == 7 && w[1][0] == '#')
    {
        p->kind = Part::Light;
        char* end = nullptr;
        const unsigned long rgb = std::strtoul(w[i++].c_str() + 1, &end, 16);
        if(*end)
            return false;
        p->colour = (std::uint32_t)((rgb & 0xFF) << 16 | (rgb & 0xFF00) | (rgb >> 16 & 0xFF));
    }
    else
        return false;
    if(i >= w.size() || !Number(w[i++], 0.f, 1.f, &p->level))
        return false;
    p->sustain = sustain;
    for(; i < w.size(); ++i)
    {
        std::string key, value;
        float n = 0.f;
        if(!Pair(w[i], &key, &value))
            return false;
        if(key == "cells")
        {
            if(!Cells(value, &p->cells))
                return false;
        }
        else if(key == "from" && value == "movement")
            p->from_movement = true;
        else if(key == "speed" && Number(value, 0.f, 1.f, &n))
            p->speed = n;
        else if(key == "at" && Number(value, 0.f, 60000.f, &n))
            p->at_ms = (std::uint32_t)n;
        else if(key == "attack" && Number(value, 0.f, 60000.f, &n))
            p->attack_ms = (std::uint32_t)n;
        else if(key == "hold" && Number(value, 0.f, 60000.f, &n))
            p->hold_ms = (std::uint32_t)n;
        else if(key == "release" && Number(value, 0.f, 60000.f, &n))
            p->release_ms = (std::uint32_t)n;
        else
            return false;
    }
    return true;
}

/** "3.8 left=0.38 right=0.44 fan=0.6" */
bool ParseCue(const std::vector<std::string>& w, const Scene& scene, SceneKey* k)
{
    *k = SceneKey{};
    if(!Number(w[0], 0.f, 36000.f, &k->at) || (!scene.keys.empty() && k->at <= scene.keys.back().at))
        return false;
    for(std::size_t i = 1; i < w.size(); ++i)
    {
        std::string key, value;
        if(!Pair(w[i], &key, &value))
            return false;
        float* to = key == "left" ? &k->left : key == "right" ? &k->right : key == "fan" ? &k->fan : nullptr;
        if(!to || !Number(value, 0.f, 1.f, to))
            return false;
    }
    return true;
}

/** "3.4 play=scene_blast" */
bool ParsePlay(const std::vector<std::string>& w, ScenePlay* p)
{
    std::string key;
    return w.size() == 2 && Number(w[0], 0.f, 36000.f, &p->at) && Pair(w[1], &key, &p->ev) && key == "play" && !p->ev.empty();
}

/** Adds the text's events and scenes to `set`; one already there is replaced. A line
 *  that makes no sense is reported and skipped, the rest still counts. */
int Parse(const char* text, [[maybe_unused]] const char* file, FxSet& set)
{
    [[maybe_unused]] int line_no = 0; /* for the log */
    int bad = 0;
    std::vector<std::size_t> defs; /* the event(s) the next lines belong to */
    Scene* scene = nullptr;
    const char* p = text;
    if(std::strncmp(p, "\xEF\xBB\xBF", 3) == 0)
        p += 3; /* Notepad's mark */
    while(*p)
    {
        const char* nl = std::strchr(p, '\n');
        const std::string line(p, nl ? (std::size_t)(nl - p) : std::strlen(p));
        p = nl ? nl + 1 : p + line.size();
        ++line_no;
        const std::vector<std::string> w = Words(line);
        if(w.empty() || w[0][0] == '#')
            continue;
        bool ok = true;
        if(w[0] == "event")
        {
            scene = nullptr;
            defs.clear();
            std::size_t names = w.size() - 1;
            std::string stop;
            if(w.size() > 3 && w[w.size() - 2] == "until")
            {
                names -= 2;
                stop = w.back();
            }
            ok = names > 0;
            for(std::size_t n = 1; ok && n <= names; ++n)
            {
                std::size_t at = 0;
                while(at < set.defs.size() && set.defs[at].ev != w[n])
                    ++at;
                if(at == set.defs.size())
                    set.defs.push_back(FxDef{});
                set.defs[at] = FxDef{w[n], stop, {}};
                defs.push_back(at);
            }
        }
        else if(w[0] == "scene")
        {
            defs.clear();
            scene = nullptr;
            ok = w.size() == 2;
            if(ok)
            {
                for(Scene& s : set.scenes)
                    if(s.name == w[1])
                        scene = &s;
                if(!scene)
                {
                    set.scenes.push_back(Scene{});
                    scene = &set.scenes.back();
                }
                *scene = Scene{w[1], {}, {}};
            }
        }
        else if(!defs.empty())
        {
            FxPart part;
            ok = ParsePart(w, !set.defs[defs[0]].stop.empty(), &part);
            for(std::size_t d : defs)
                if(ok)
                    set.defs[d].parts.push_back(part);
        }
        else if(scene)
        {
            SceneKey k;
            ScenePlay play;
            if(ParsePlay(w, &play))
                scene->plays.push_back(play);
            else if((ok = ParseCue(w, *scene, &k)))
                scene->keys.push_back(k);
        }
        else
            ok = false;
        if(!ok)
        {
            ++bad;
            GW_LOG_ALWAYS("kit.fx", "%s line %d: not understood, skipped: %s", file, line_no, line.c_str());
        }
    }
    return bad;
}

const FxSet& Fx()
{
    static const FxSet* standard = [] {
        auto* s = new FxSet;
        Parse(kStandardFx, "standard", *s);
        return s;
    }();
    const FxSet* s = g_fx.load();
    return s ? *s : *standard;
}

const FxDef* Find(const char* ev)
{
    for(const FxDef& d : Fx().defs)
        if(d.ev == ev)
            return &d;
    return nullptr;
}

struct Voice
{
    const FxDef* def = nullptr;
    const FxPart* part = nullptr;
    std::uint32_t start = 0, released = 0;
    float rel_from = 0.f;
};

constexpr int kVoices = 48;
Voice g_voice[kVoices];
SRWLOCK g_fx_lock = SRWLOCK_INIT;

float Envelope(const Voice& v, std::uint32_t now, bool* done)
{
    const FxPart& p = *v.part;
    *done = false;
    if(v.released)
    {
        const float t = (float)(now - v.released) / (float)(p.release_ms ? p.release_ms : 1);
        if(t >= 1.f)
            *done = true;
        return t >= 1.f ? 0.f : v.rel_from * (1.f - t);
    }
    if(now - v.start < p.at_ms)
        return 0.f;
    const std::uint32_t t = now - v.start - p.at_ms;
    if(t < p.attack_ms)
        return (float)t / (float)p.attack_ms;
    if(p.sustain || t < (std::uint32_t)p.attack_ms + p.hold_ms)
        return 1.f;
    const float r = (float)(t - p.attack_ms - p.hold_ms) / (float)(p.release_ms ? p.release_ms : 1);
    if(r >= 1.f)
        *done = true;
    return r >= 1.f ? 0.f : 1.f - r;
}

/** Now, never 0 (0 = not yet). */
std::uint32_t Stamp()
{
    const std::uint32_t t = GetTickCount();
    return t ? t : 1u;
}

/** Milliseconds from a stamp to `now`; one the other thread set just after `now` was
 *  read counts as this moment, not as 49 days ago. */
std::uint32_t Since(std::uint32_t now, std::uint32_t stamp)
{
    const auto d = (std::int32_t)(now - stamp);
    return d > 0 ? (std::uint32_t)d : 0u;
}

/* ================================================================ controller rumble */

std::atomic<std::uint32_t> g_pad[4]{};    /* left motor << 16 | right motor */
std::atomic<std::uint32_t> g_pad_ms{0};   /* last time the game set one */
std::atomic<std::uint32_t> g_frame_ms{0}; /* last frame the game showed */

/** 0..1 now. A motor left on counts for 5 s at most, and not while the game is
 *  minimised or stuck: a real controller would go on, but nobody holds this one. */
float PadLevel(std::uint32_t now)
{
    if(Since(now, g_pad_ms.load()) > 5000 || Since(now, g_frame_ms.load()) > 1000)
        return 0.f;
    float best = 0.f;
    for(const auto& p : g_pad)
    {
        const std::uint32_t v = p.load();
        const float left = (float)(v >> 16) / 65535.f, right = 0.75f * (float)(v & 0xFFFF) / 65535.f;
        best = left > best ? left : best;
        best = right > best ? right : best;
    }
    return best < 0.03f ? 0.f : best;
}

/* ================================================================ wind direction */

/* Where the air of the player's own movement comes from: radians from the way they
 * look, 0 = in the face, + = from the right. Games that know it set it; others leave
 * it and get all fans. */
std::atomic<float> g_wind_angle{0.f};
std::atomic<std::uint32_t> g_wind_ms{0};

} // namespace

void WindFrom(float angle)
{
    g_wind_angle = angle;
    g_wind_ms = Stamp();
}

namespace
{

/** Share of a compass cell's fan in wind from `angle`; the centre has none of its own. */
float WindShare(float angle, int c)
{
    static const float kCell[9] = {-0.785f, 0.f, 0.785f, -1.571f, 0.f, 1.571f, -2.356f, 3.142f, 2.356f};
    const float k = c == 4 ? 0.f : std::cos(angle - kCell[c]);
    return k > 0.f ? k : 0.f;
}

/* ================================================================ hit direction */

/* Where the last hit came from: radians, 0 = ahead, + = to the right. */
std::atomic<float> g_hit_angle{0.f};
std::atomic<std::uint32_t> g_hit_ms{0};
/* How far and how high the shooter was, when known (metres; radians, + = above). */
std::atomic<float> g_hit_metres{-1.f};
std::atomic<float> g_hit_rise{0.f};

/** The feel of the last hit, `ms` after it: times its rumble. Mid range is the plain
 *  hit. From far off: a short light crack. From behind: a double knock. */
float HitFeel(std::uint32_t ms)
{
    float k = 1.f;
    const float metres = g_hit_metres.load();
    if(metres > 15.f)
    {
        const float distant = metres >= 45.f ? 1.f : (metres - 15.f) / 30.f;
        const float crack = ms < 90 ? 0.65f : ms < 220 ? 0.65f - 0.45f * (float)(ms - 90) / 130.f : 0.2f;
        k = 1.f + (crack - 1.f) * distant;
    }
    if(std::cos(g_hit_angle.load()) < -0.5f && ms >= 120 && ms < 210)
        k *= 0.1f; /* the gap between the two knocks */
    return k;
}

/** A close shot shoves: rumble held on after the hit itself, 0..1. */
float HitPush(std::uint32_t ms)
{
    const float metres = g_hit_metres.load();
    if(metres < 0.f || metres >= 8.f || !g_hit_ms.load() || ms >= 700)
        return 0.f;
    const float near_by = metres <= 4.f ? 1.f : (8.f - metres) / 4.f;
    return near_by * (ms < 450 ? 0.85f : 0.85f * (float)(700 - ms) / 250.f);
}

/** Light of the last hit on a layer (0 top, 1 middle, 2 bottom): level shots light all
 *  three; one from above falls from the ceiling down, one from below climbs. */
float HitLayer(int layer, std::uint32_t ms)
{
    const float rise = g_hit_rise.load();
    if(std::fabs(rise) < 0.21f) /* 12 degrees */
        return 1.f;
    const int step = rise > 0.f ? layer : 2 - layer;
    static const float kLevel[3] = {1.f, 0.6f, 0.3f};
    return ms >= (std::uint32_t)step * 70u ? kLevel[step] : 0.f;
}

/** How much of a hit from `angle` the left and right rumbler play: both for one from
 *  ahead or behind, one alone for one clearly from the side. */
void HitSides(float angle, float* left, float* right)
{
    const float side = std::sin(angle);
    const float l = 1.f - 1.6f * (side > 0.f ? side : 0.f), r = 1.f + 1.6f * (side < 0.f ? side : 0.f);
    *left = l > 0.f ? l : 0.f;
    *right = r > 0.f ? r : 0.f;
}

const char* HitName(float angle)
{
    static const char* const k[8] = {"ahead", "ahead right", "right", "behind right", "behind", "behind left", "left", "ahead left"};
    return k[((int)std::lround(angle / 0.7854f) + 8) & 7];
}

/** Light of a hit from `angle` on compass cell c: full towards it, a trace opposite. */
float HitGlow(float angle, int c)
{
    static const float kCell[9] = {-0.785f, 0.f, 0.785f, -1.571f, 0.f, 1.571f, -2.356f, 3.142f, 2.356f};
    if(c == 4)
        return 0.4f;
    const float k = std::cos(angle - kCell[c]);
    return k > 0.1f ? k : 0.1f;
}

/* ================================================================ camera shake */

/* Shakes the game is playing, added up per frame by a hook (1.0 = its default shake),
 * for the left and right rumbler. */
enum ShakeOf
{
    SHAKE_LEFT, SHAKE_RIGHT, SHAKE_HIT_LEFT, SHAKE_HIT_RIGHT, SHAKES
};
std::atomic<std::uint32_t> g_shake_sum[SHAKES]{}; /* thousandths, since the last frame */
std::atomic<float> g_shake[SHAKES]{};             /* rumble 0..1 */
std::atomic<float> g_shake_air{0.f};              /* fan 0..1 */

} // namespace

void Frame(std::uint32_t now, const char* game)
{
    g_frame_ms = now;
    static std::uint32_t s_last = 0;
    const float dt = now - s_last < 200 ? (float)(now - s_last) / 1000.f : 0.2f;
    s_last = now;
    float most = 0.f, scenery = 0.f;
    for(int side = 0; side < SHAKES; ++side)
    {
        const float sum = (float)g_shake_sum[side].exchange(0) / 1000.f;
        /* The cues run from 0.1 (a truck idling) to 3 (a gate blown up): the root
         * keeps the small ones noticeable and the big ones at full. */
        float want = 0.58f * std::sqrt(sum);
        want = want > 1.f ? 1.f : want < 0.06f ? 0.f : want;
        const float was = g_shake[side].load();
        /* A frame that ran no game step must not chop the rumble up. */
        const float down = was - dt * 4.f;
        g_shake[side] = want > down ? want : down > 0.f ? down : 0.f;
        most = want > most ? want : most;
        scenery = side <= SHAKE_RIGHT && want > scenery ? want : scenery;
    }
    static bool s_on = false;
    if(most > 0.f && !s_on)
    {
        GW_LOG_ALWAYS("game.shake", "%s rumble %.2f", game, most);
    }
    s_on = false;
    for(const auto& s : g_shake)
        s_on = s_on || s.load() > 0.f;
    /* A blast moves air; an idling engine does not. Fans are slow, so let it hang on. */
    float air = (scenery - 0.5f) * 1.6f; /* a bullet is not a blast */
    air = air > 0.8f ? 0.8f : air;
    const float left = g_shake_air.load() - dt * 0.9f;
    g_shake_air = air > left ? air : left > 0.f ? left : 0.f;
}

/* ================================================================ timed scenes */

namespace
{
/* What the running scene wants now; the light thread eases towards it, and lets go
 * when no one has renewed it for a moment (skipped, paused, over). */
std::atomic<float> g_scene_left{0.f}, g_scene_right{0.f}, g_scene_fan{0.f};
std::atomic<std::uint32_t> g_scene_ms{0};
/* The scene and second of the call before. */
std::atomic<const Scene*> g_scene_last{nullptr};
std::atomic<float> g_scene_was{0.f};

/** Starts the events whose moment came since the last call. One joined half-way, or
 *  after a jump, does not get the blasts it missed. */
void ScenePlays(const Scene& scene, float at)
{
    constexpr float kLate = 0.5f;
    const bool same = g_scene_last.exchange(&scene) == &scene;
    float was = g_scene_was.exchange(at);
    if(!same || at < was)
        was = at < kLate ? -1.f : at;
    for(const ScenePlay& p : scene.plays)
        if(p.at > was && p.at <= at && p.at >= at - kLate)
            Trigger(p.ev.c_str());
}
} // namespace

/** The scene is at `at` seconds: rumble and fan between its two nearest cues. */
void SceneAt(const char* name, float at)
{
    const Scene* scene = nullptr;
    for(const Scene& s : Fx().scenes)
        if(s.name == name)
            scene = &s;
    if(!scene)
        return;
    ScenePlays(*scene, at);
    if(scene->keys.empty())
        return;
    const std::vector<SceneKey>& keys = scene->keys;
    SceneKey k = keys.front();
    if(at >= keys.back().at)
        k = keys.back();
    else
        for(std::size_t i = 1; i < keys.size(); ++i)
            if(at < keys[i].at)
            {
                const SceneKey &a = keys[i - 1], &b = keys[i];
                float t = (at - a.at) / (b.at - a.at);
                t = t < 0.f ? 0.f : t;
                k = SceneKey{at, a.left + (b.left - a.left) * t, a.right + (b.right - a.right) * t,
                             a.fan + (b.fan - a.fan) * t};
                break;
            }
    g_scene_left = k.left;
    g_scene_right = k.right;
    g_scene_fan = k.fan;
    g_scene_ms = Stamp();
}

void Shake(float strength)
{
    if(!(strength > 0.f && strength < 1000.f))
        return;
    g_shake_sum[SHAKE_LEFT] += (std::uint32_t)(strength * 1000.f);
    g_shake_sum[SHAKE_RIGHT] += (std::uint32_t)(strength * 1000.f);
}

void HitShake(float strength, float angle, bool began)
{
    if(!(strength > 0.f && strength < 1000.f))
        return;
    float left, right;
    HitSides(angle, &left, &right);
    if(began)
    {
        g_hit_angle = angle;
        g_hit_metres = -1.f; /* HitRange may fill these in at the end of the frame */
        g_hit_rise = 0.f;
        g_hit_ms = Stamp();
    }
    /* The level is the root of this sum, so the share has to go in squared. */
    g_shake_sum[SHAKE_HIT_LEFT] += (std::uint32_t)(strength * 1000.f * left * left);
    g_shake_sum[SHAKE_HIT_RIGHT] += (std::uint32_t)(strength * 1000.f * right * right);
}

void HitRange(float metres, float rise)
{
    if(metres >= 0.f)
    {
        g_hit_metres = metres;
        g_hit_rise = rise;
        GW_LOG_ALWAYS("game.hit_from", "%s, %.0f m, %+.0f deg up", HitName(g_hit_angle.load()), metres, rise * 57.2958f);
    }
    else
        GW_LOG_ALWAYS("game.hit_from", "%s, distance unknown", HitName(g_hit_angle.load()));
}

int LoadFx(const char* text, const char* file)
{
    auto* s = new FxSet(Fx()); /* the old one stays: a voice may still play from it */
    const int bad = Parse(text, file, *s);
    g_fx = s;
    return bad;
}

void Trigger(const char* ev)
{
    const std::uint32_t now = GetTickCount();
    AcquireSRWLockExclusive(&g_fx_lock);
    /* Release what this event stops. */
    for(Voice& v : g_voice)
        if(v.def && !v.def->stop.empty() && !v.released && v.def->stop == ev)
        {
            bool done;
            v.rel_from = Envelope(v, now, &done);
            v.released = now;
        }
    if(const FxDef* found = Find(ev))
    {
        const FxDef& d = *found;
        for(const FxPart& each : d.parts)
        {
            const FxPart* part = &each;
            /* The same part playing again (rapid fire) restarts its own voice;
             * a held part already running is left alone. */
            Voice* slot = nullptr;
            for(Voice& v : g_voice)
                if(v.part == part && (!part->sustain || !v.released))
                    slot = &v;
            if(slot && part->sustain)
                continue;
            if(!slot)
                for(Voice& v : g_voice)
                    if(!v.def)
                    {
                        slot = &v;
                        break;
                    }
            if(!slot) /* all busy: take the oldest short one, never a held one */
                for(Voice& v : g_voice)
                    if(!v.part->sustain && (!slot || now - v.start > now - slot->start))
                        slot = &v;
            if(!slot)
                continue;
            *slot = Voice{&d, part, now, 0, 0.f};
        }
    }
    ReleaseSRWLockExclusive(&g_fx_lock);
}

#ifdef GW_DEV_LOG
namespace
{
/* How busy the kit is, for the log: a line every 10 s of play in which anything ran. Too
 * much rumble numbs, so this shows how much there is, in how many pieces, and from what.
 * Light thread only. */
struct Busy
{
    struct Cause
    {
        std::string name;
        std::uint32_t ms;
    };
    std::uint32_t last = 0, ms = 0, left = 0, right = 0, on = 0, strong = 0, fan = 0;
    std::uint32_t run = 0, longest = 0, pieces = 0; /* one unbroken stretch of rumble */
    std::uint32_t total_ms = 0, total_on = 0;
    std::vector<Cause> causes;
} g_busy;

void CountBusy(std::uint32_t now, const float* fan9, const float* rumble9, const std::string& cause)
{
    Busy& b = g_busy;
    const std::uint32_t dt = now - b.last < 200 ? now - b.last : 0;
    b.last = now;
    if(Since(now, g_frame_ms.load()) > 1000)
        return; /* minimised or loading: not play */
    float left = 0.f, right = 0.f, fan = 0.f;
    for(int c = 0; c < 9; ++c)
    {
        if(c % 3 != 2)
            left = (std::max)(left, rumble9[c]);
        if(c % 3 != 0)
            right = (std::max)(right, rumble9[c]);
        fan = (std::max)(fan, fan9[c]);
    }
    constexpr float kFelt = 0.05f, kStrong = 0.6f;
    const float most = (std::max)(left, right);
    b.ms += dt;
    b.left += left > kFelt ? dt : 0;
    b.right += right > kFelt ? dt : 0;
    b.fan += fan > kFelt ? dt : 0;
    b.strong += most >= kStrong ? dt : 0;
    if(most > kFelt)
    {
        b.pieces += b.run == 0;
        b.run += dt ? dt : 1;
        b.on += dt;
        b.longest = (std::max)(b.longest, b.run);
        auto at = std::find_if(b.causes.begin(), b.causes.end(), [&](const Busy::Cause& c) { return c.name == cause; });
        if(at == b.causes.end())
            at = b.causes.insert(at, Busy::Cause{cause, 0});
        at->ms += dt;
    }
    else
        b.run = 0;
    if(b.ms < 10000)
        return;
    b.total_ms += b.ms;
    b.total_on += b.on;
    if(b.on || b.fan)
    {
        const auto share = [&](std::uint32_t part) { return (int)(100u * part / b.ms); };
        char d[240];
        std::snprintf(d, sizeof(d), "rumble %d%% (left %d%% right %d%% strong %d%%) in %u pieces, longest %.1f s; fans %d%%; so far rumble %d%% of %u s; from",
                      share(b.on), share(b.left), share(b.right), share(b.strong), b.pieces, (float)b.longest / 1000.f,
                      share(b.fan), (int)(100ull * b.total_on / b.total_ms), b.total_ms / 1000u);
        std::string line = d;
        std::sort(b.causes.begin(), b.causes.end(), [](const Busy::Cause& x, const Busy::Cause& y) { return x.ms > y.ms; });
        for(std::size_t i = 0; i < b.causes.size() && i < 6; ++i)
            line += (i ? ", " : " ") + b.causes[i].name + " " + std::to_string(share(b.causes[i].ms)) + "%";
        if(b.causes.empty())
            line += " nothing";
        GW_CAPTURE(LogApiAlways("fx.busy", line.c_str()));
    }
    const Busy was = b;
    b = Busy{};
    b.last = was.last, b.run = b.longest = was.run, b.pieces = was.run != 0; /* a stretch goes on */
    b.total_ms = was.total_ms, b.total_on = was.total_on;
}
} // namespace
#endif

bool Mix(std::uint32_t now, std::uint32_t* grid27, float* fan9, float* rumble9, float* speed9, std::uint8_t* wave9)
{
    bool any = false;
    float light[27][3]{}; /* layer * 9 + cell, like the grid */
    float light_a[27]{};
    const std::uint32_t since_hit = Since(now, g_hit_ms.load());
#ifdef GW_DEV_LOG
    float strongest = 0.f; /* rumble, and what it comes from */
    static std::string s_cause;
    const auto because = [&strongest](float level, const char* what) {
        if(level > strongest)
            strongest = level, s_cause = what;
    };
#else
    const auto because = [](float, const char*) {};
#endif
    AcquireSRWLockExclusive(&g_fx_lock);
    for(Voice& v : g_voice)
    {
        if(!v.def)
            continue;
        bool done;
        const float e = Envelope(v, now, &done) * v.part->level;
        if(done)
        {
            v = Voice{};
            continue;
        }
        any = true;
        const FxPart& p = *v.part;
        /* A hit plays on the side it came from, when the game told us (within a frame
         * or two of the health change; older news belongs to another hit). */
        const bool aimed = v.def->ev.compare(0, 4, "hit_") == 0 && g_hit_ms.load() != 0
                           && (std::int32_t)(g_hit_ms.load() - v.start) > -150;
        float left = 1.f, right = 1.f;
        if(aimed)
            HitSides(g_hit_angle.load(), &left, &right);
        const bool run_wind = p.kind == Part::Fan && g_wind_ms.load() != 0 && Since(now, g_wind_ms.load()) < 2000
                              && p.from_movement;
        for(int c = 0; c < 9; ++c)
        {
            if(!(p.cells & (1u << c)))
                continue;
            float here = e;
            if(aimed && p.kind == Part::Rumble)
                here *= (c % 3 == 0 ? left : c % 3 == 2 ? right : left < right ? left : right) * HitFeel(since_hit);
            else if(aimed && p.kind == Part::Light)
                here *= HitGlow(g_hit_angle.load(), c);
            else if(run_wind)
                here *= WindShare(g_wind_angle.load(), c);
            switch(p.kind)
            {
            case Part::Fan:
                if(here > fan9[c])
                    fan9[c] = here;
                break;
            case Part::Rumble:
                if(here > rumble9[c])
                {
                    rumble9[c] = here;
                    because(here, v.def->ev.c_str());
                    speed9[c] = p.speed;
                    wave9[c] = p.wave;
                }
                break;
            case Part::Light:
                for(int layer = 0; layer < 3; ++layer)
                {
                    const int z = layer * 9 + c;
                    const float a = aimed ? here * HitLayer(layer, since_hit) : here;
                    if(a <= light_a[z])
                        continue;
                    light_a[z] = a;
                    light[z][0] = (float)(p.colour & 0xFF) / 255.f;
                    light[z][1] = (float)((p.colour >> 8) & 0xFF) / 255.f;
                    light[z][2] = (float)((p.colour >> 16) & 0xFF) / 255.f;
                }
                break;
            }
        }
    }
    ReleaseSRWLockExclusive(&g_fx_lock);
    /* A timed scene: slow prop throb, the two sides a little out of step. */
    static float s_left = 0.f, s_right = 0.f, s_fan = 0.f;
    static std::uint32_t s_scene_at = 0;
    {
        const float dt = now - s_scene_at < 200 ? (float)(now - s_scene_at) / 1000.f : 0.2f;
        s_scene_at = now;
        const bool live = g_scene_ms.load() != 0 && Since(now, g_scene_ms.load()) < 250;
        const auto ease = [dt](float& v, float want, float seconds) {
            v += (want - v) * (1.f - std::exp(-dt / seconds));
            if(want == 0.f && v < 0.01f)
                v = 0.f;
        };
        ease(s_left, live ? g_scene_left.load() : 0.f, live ? 0.06f : 0.25f);
        ease(s_right, live ? g_scene_right.load() : 0.f, live ? 0.06f : 0.25f);
        ease(s_fan, live ? g_scene_fan.load() : 0.f, live ? 0.10f : 0.40f);
    }
    if(s_left > 0.f || s_right > 0.f || s_fan > 0.f)
    {
        any = true;
        for(int c = 0; c < 9; ++c)
        {
            const float v = c % 3 == 0 ? s_left : c % 3 == 2 ? s_right : 0.f;
            if(v > rumble9[c])
            {
                rumble9[c] = v;
                because(v, "scene");
                speed9[c] = c % 3 == 0 ? 0.10f : 0.18f;
                wave9[c] = AmbxWave::Engine;
            }
            fan9[c] = s_fan > fan9[c] ? s_fan : fan9[c];
        }
    }
    const bool showing = Since(now, g_frame_ms.load()) <= 1000;
    const float feel = HitFeel(since_hit);
    const auto shake_of = [&](ShakeOf scenery, ShakeOf hit) {
        float push_l, push_r;
        HitSides(g_hit_angle.load(), &push_l, &push_r);
        const float push = HitPush(since_hit) * (hit == SHAKE_HIT_LEFT ? push_l : push_r);
        const float a = g_shake[scenery].load(), b = (g_shake[hit].load() > push ? g_shake[hit].load() : push) * feel;
        return !showing ? 0.f : a > b ? a : b;
    };
    const float shake_l = shake_of(SHAKE_LEFT, SHAKE_HIT_LEFT), shake_r = shake_of(SHAKE_RIGHT, SHAKE_HIT_RIGHT);
    const float air = showing ? g_shake_air.load() : 0.f;
    const float pad_only = PadLevel(now);
    if(air > 0.f)
    {
        any = true;
        for(int c = 0; c < 9; ++c)
            fan9[c] = air > fan9[c] ? air : fan9[c];
    }
    if(pad_only > 0.f || shake_l > 0.f || shake_r > 0.f)
    {
        any = true;
        for(int c = 0; c < 9; ++c)
        {
            /* The middle counts for both sides, so it only gets what both have. */
            const float shake = c % 3 == 0 ? shake_l : c % 3 == 2 ? shake_r : shake_l < shake_r ? shake_l : shake_r;
            const float level = pad_only > shake ? pad_only : shake;
            if(level > rumble9[c])
            {
                rumble9[c] = level;
                because(level, pad_only > shake ? "controller rumble" : "camera shake");
                speed9[c] = 1.f;
                wave9[c] = AmbxWave::None; /* follow the game's own curve as it is */
            }
        }
    }
    for(int z = 0; z < 27; ++z)
    {
        if(light_a[z] <= 0.f)
            continue;
        const float a = light_a[z] > 1.f ? 1.f : light_a[z];
        std::uint32_t& g = grid27[z];
        std::uint32_t out = 0;
        for(int ch = 0; ch < 3; ++ch)
        {
            const float base = (float)((g >> (ch * 8)) & 0xFF) / 255.f;
            const float v = base + (light[z][ch] - base) * a;
            out |= (std::uint32_t)(v * 255.f + 0.5f) << (ch * 8);
        }
        g = out;
    }
#ifdef GW_DEV_LOG
    CountBusy(now, fan9, rumble9, s_cause);
#endif
    return any;
}

void PadRumble(unsigned pad, std::uint16_t left, std::uint16_t right)
{
    if(pad >= 4)
        return;
    const std::uint32_t v = (std::uint32_t)left << 16 | right;
    const std::uint32_t was = g_pad[pad].exchange(v);
    g_pad_ms = GetTickCount();
    if((was == 0) != (v == 0)) /* started or stopped */
    {
        GW_LOG_ALWAYS("pad.rumble", "pad %u rumble %s left %u right %u", pad, v ? "on" : "off", left, right);
    }
}

} // namespace AmbxFeel
