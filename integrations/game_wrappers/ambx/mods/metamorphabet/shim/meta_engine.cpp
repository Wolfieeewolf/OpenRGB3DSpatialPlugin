// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "meta_engine.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <vector>

namespace MetaEngine
{
namespace
{

/* ---- Colour helpers ----------------------------------------------------------------- */

Rgb HexText(const char* s)
{
    const std::uint32_t c = (std::uint32_t)std::strtoul(s, nullptr, 16);
    return {((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f};
}
Rgb Mix(Rgb a, Rgb b, float t)
{
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}
Rgb Scale(Rgb a, float k)
{
    return {a.r * k, a.g * k, a.b * k};
}
Rgb Add(Rgb a, Rgb b)
{
    return {a.r + b.r, a.g + b.g, a.b + b.b};
}
float Luma(Rgb a)
{
    return 0.3f * a.r + 0.59f * a.g + 0.11f * a.b;
}
float Peak(Rgb a)
{
    return std::max({a.r, a.g, a.b});
}
float Clamp01(float v)
{
    return std::clamp(v, 0.f, 1.f);
}
float Smooth(float x)
{
    x = Clamp01(x);
    return x * x * (3.f - 2.f * x);
}
/* A screen colour as a light: a little more saturated and at full brightness, so the effect's
   level alone says how bright it is. Nearly black colours stay dark (a zebra's black stripe). */
Rgb Vivid(Rgb c)
{
    const float mx = Peak(c);
    if(mx < 0.01f)
        return {0, 0, 0};
    const float l = Luma(c), sat = 1.3f;
    const Rgb s = {Clamp01(l + (c.r - l) * sat), Clamp01(l + (c.g - l) * sat), Clamp01(l + (c.b - l) * sat)};
    return Scale(s, std::min(1.f, mx / 0.3f) / std::max(Peak(s), 0.01f));
}

/* ---- Palettes: the game's own palettes.xml ------------------------------------------- */

struct Palette
{
    Rgb bg;
    std::vector<Rgb> accents;         /* bright colours of the set, in file order */
    std::map<std::string, Rgb> named; /* every named colour (first one wins) */
};
std::map<std::string, Palette> g_palettes;

std::string Attr(const std::string& tag, const char* key)
{
    const std::string k = std::string(key) + "=\"";
    size_t p = tag.find(k);
    if(p == std::string::npos)
        return {};
    p += k.size();
    return tag.substr(p, tag.find('"', p) - p);
}

/* ---- Effects file: the language is described in amBX\metamorphabet.fx ------------------ */

struct Num
{
    float a = 0, b = 0; /* a + b*v */
    float Eval(float v) const { return a + b * v; }
};

float g_phase_len = 1.f; /* seconds of the phase that fired the current rule */

/* "0.6", "0.6v", "0.2+0.6v", or "0.5P": a part of the current phase length */
Num ParseNum(const std::string& s, float def)
{
    Num n;
    n.a = def;
    if(s.empty())
        return n;
    if(s.back() == 'P')
    {
        n.a = (s.size() == 1 ? 1.f : (float)std::atof(s.c_str())) * g_phase_len;
        return n;
    }
    const size_t vp = s.find('v');
    if(vp == std::string::npos)
    {
        n.a = (float)std::atof(s.c_str());
        return n;
    }
    const std::string head = s.substr(0, vp);
    const size_t plus = head.find_last_of("+-");
    if(plus == std::string::npos || plus == 0)
    {
        n.a = 0;
        n.b = head.empty() ? 1.f : (float)std::atof(head.c_str());
        return n;
    }
    n.a = (float)std::atof(head.substr(0, plus).c_str());
    const std::string bs = head.substr(plus);
    n.b = bs.size() == 1 ? (bs[0] == '-' ? -1.f : 1.f) : (float)std::atof(bs.c_str());
    return n;
}

struct Step
{
    std::string kind;
    std::map<std::string, std::string> kv;
    std::string Get(const char* k, const char* def = "") const
    {
        const std::map<std::string, std::string>::const_iterator it = kv.find(k);
        return it == kv.end() ? def : it->second;
    }
    bool Has(const char* k) const { return kv.count(k) != 0; }
    float N(const char* k, float def, float v) const { return ParseNum(Get(k), def).Eval(v); }
};

struct Rule
{
    bool rolling = false;
    bool feel = false; /* fan/rumble pass */
    std::string pattern;
    std::string scene;                  /* only in this set ("" = any) */
    float vmin = -1, vmax = 2;          /* only when the event value is in range */
    float gap = 0;                      /* at most once per gap seconds */
    std::map<std::string, double> last; /* rolling: per event name; one-shot: under "" */
    std::vector<Step> steps;
};
std::vector<Rule> g_rules;
std::vector<std::string> g_fx_files; /* every file read, and when it last changed */
std::vector<std::filesystem::file_time_type> g_fx_times;

bool Glob(const char* p, const char* s)
{
    if(*p == 0)
        return *s == 0;
    if(*p == '*')
        return Glob(p + 1, s) || (*s && Glob(p, s + 1));
    return *s && (*p == *s) && Glob(p + 1, s + 1);
}

std::vector<std::string> Split(const std::string& s, char sep)
{
    std::vector<std::string> v;
    size_t p = 0, q;
    while((q = s.find(sep, p)) != std::string::npos)
    {
        v.push_back(s.substr(p, q - p));
        p = q + 1;
    }
    v.push_back(s.substr(p));
    return v;
}

/* The words of a line. '#' starts a comment unless it starts a colour (after = , ~ or |). */
std::vector<std::string> Words(const std::string& s)
{
    std::vector<std::string> tok;
    std::string w;
    for(size_t i = 0; i <= s.size(); ++i)
    {
        const char c = i < s.size() ? s[i] : ' ';
        const bool colour = i > 0 && std::string("=,~|").find(s[i - 1]) != std::string::npos;
        const bool comment = c == '#' && !colour;
        if(comment || std::isspace((unsigned char)c))
        {
            if(!w.empty())
                tok.push_back(w);
            w.clear();
            if(comment)
                break;
            continue;
        }
        w += c;
    }
    return tok;
}

bool ParseFxFile(const std::string& path, std::vector<Rule>& rules, std::vector<std::string>& files, int depth)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if(!f)
        return false;
    files.push_back(path);
    std::string scene;
    const std::string dir = path.substr(0, path.find_last_of("\\/") + 1);
    char line[4096];
    while(std::fgets(line, sizeof(line), f))
    {
        std::vector<std::string> tok = Words(line);
        if(tok.empty())
            continue;
        if(tok[0] == "include" && tok.size() >= 2)
        {
            if(depth < 4)
                ParseFxFile(dir + tok[1], rules, files, depth + 1);
            continue;
        }
        if(tok[0] == "scene" && tok.size() >= 2)
        {
            scene = tok[1] == "*" ? "" : tok[1];
            continue;
        }
        const bool feel = tok[0] == "feel" && tok.size() >= 3;
        if(feel)
            tok.erase(tok.begin());
        const bool rule = (tok[0] == "on" || tok[0] == "roll") && tok.size() >= 2;
        Step st;
        for(size_t k = rule ? 2 : 1; k < tok.size(); ++k)
        {
            const size_t eq = tok[k].find('=');
            if(eq != std::string::npos)
                st.kv[tok[k].substr(0, eq)] = tok[k].substr(eq + 1);
        }
        if(rule)
        {
            Rule r;
            r.rolling = tok[0] == "roll";
            r.feel = feel;
            r.pattern = tok[1];
            r.scene = scene;
            r.vmin = st.N("min", -1.f, 0);
            r.vmax = st.N("max", 2.f, 0);
            r.gap = st.N("gap", !feel ? 0.f : r.rolling ? 0.05f : 0.2f, 0);
            rules.push_back(r);
        }
        else if(!rules.empty())
        {
            st.kind = tok[0];
            rules.back().steps.push_back(st);
        }
    }
    std::fclose(f);
    return true;
}

std::vector<std::filesystem::file_time_type> FileTimes(const std::vector<std::string>& files)
{
    std::vector<std::filesystem::file_time_type> times;
    for(const std::string& f : files)
    {
        std::error_code ec;
        times.push_back(std::filesystem::last_write_time(f, ec));
    }
    return times;
}

/* ---- The amBX cube ---------------------------------------------------------------------
   x -1 left .. +1 right, y -1 front (N, the screen) .. +1 back (S), z +1 top .. -1 bottom. */

struct Vec
{
    float x = 0, y = 0, z = 0;
};

constexpr float kSpotX[kSpots] = {-1, 0, 1, -1, 0, 1, -1, 0, 1};
constexpr float kSpotY[kSpots] = {-1, -1, -1, 0, 0, 0, 1, 1, 1};
/* Clockwise position around the ring seen from above, 0..7 starting at N. */
constexpr int kRingPos[kSpots] = {7, 0, 1, 6, -1, 2, 5, 4, 3};

Vec Cell(int i)
{
    return {kSpotX[i % 9], kSpotY[i % 9], 1.f - (float)(i / 9)};
}

using Mask = std::uint32_t; /* 27 bits */
constexpr Mask kAll = (1u << kCells) - 1;

unsigned g_rand = 12345;
unsigned Rand()
{
    g_rand = g_rand * 1103515245u + 12345u;
    return (g_rand >> 16) & 0x7FFF;
}

Mask WordMask(const std::string& w)
{
    static const char* spots[kSpots] = {"nw", "n", "ne", "w", "c", "e", "sw", "s", "se"};
    if(w == "all" || w.empty())
        return kAll;
    if(w == "rand")
        return 1u << (Rand() % kCells);
    Mask m = 0;
    for(int i = 0; i < kCells; ++i)
    {
        const Vec c = Cell(i);
        const bool in = (w == "top" && c.z > 0) || (w == "middle" && c.z == 0) || (w == "bottom" && c.z < 0) ||
                        (w == "front" && c.y < 0) || (w == "centre" && c.y == 0) || (w == "back" && c.y > 0) ||
                        (w == "left" && c.x < 0) || (w == "mid" && c.x == 0) || (w == "right" && c.x > 0) ||
                        (w == "ring" && i % 9 != 4) || (w == "core" && i % 9 == 4) || w == spots[i % 9];
        if(in)
            m |= 1u << i;
    }
    return m;
}

/* "a,b" = either, "a+b" = both */
Mask ResolveCells(const std::string& spec)
{
    Mask m = 0;
    for(const std::string& term : Split(spec, ','))
    {
        Mask t = kAll;
        for(const std::string& w : Split(term, '+'))
            t &= WordMask(w);
        m |= t;
    }
    return m ? m : kAll;
}

Vec MaskCentre(Mask m)
{
    Vec s;
    int n = 0;
    for(int i = 0; i < kCells; ++i)
    {
        if(!(m & (1u << i)))
            continue;
        const Vec c = Cell(i);
        s = {s.x + c.x, s.y + c.y, s.z + c.z};
        ++n;
    }
    return n ? Vec{s.x / n, s.y / n, s.z / n} : s;
}

/* ---- State --------------------------------------------------------------------------- */

double g_now = 0;
Palette g_pal;
std::string g_set;
std::string g_grab; /* the part the player holds */
int g_accent_ix = 0;

/* What an event is about: how strong, where on the screen, which colour, which foot. */
struct Ctx
{
    float v = 1;
    bool has_pos = false;
    float x = 0, z = 0;
    bool has_col = false;
    Rgb col;
    float side = -1; /* turns over with every one-shot of the same name */
};

/* A thing on the screen the mod follows (sun, elephant, bird ...). */
struct Track
{
    float x = 0, z = 0;
    bool has_col = false;
    Rgb col;
};
std::map<std::string, Track> g_tracks;

struct Touch
{
    float x = 0, z = 0;
    bool down = false;
    double up_at = -1e9;
};
Touch g_touch;

float g_at_x = 0, g_at_z = 0; /* A line: place of the next event */
double g_at_until = -1;
Rgb g_obj; /* C line: colour of the object the next events are about */
double g_obj_until = -1;
Rgb g_bg, g_bg_now; /* the scene's real background, and the same easing after it */

std::map<std::string, double> g_roll_seen;
std::map<std::string, bool> g_side;

enum class Kind
{
    Flash,
    Ripple,
    Sweep,
    Sparkle,
    Orbit,
    Chase,
    Spin, /* coloured blades turning around the centre */
    Cycle /* the cells step through a list of colours */
};

constexpr int kMaxCols = 13;
constexpr float kSilent = 0.02f; /* the game also reports sounds it plays at no volume */

struct Anim
{
    Kind kind = Kind::Flash;
    Rgb col, col2;
    bool two_colour = false;
    Rgb cols[kMaxCols];
    int ncols = 0;
    Mask mask = kAll;
    double t0 = 0, dur = 0.5, attack = 0.12;
    float level = 1, level_to = 1; /* a roll moves level, place, size and colour smoothly */
    Rgb col_to;
    Vec origin; /* ripple */
    float speed = 3;
    Vec axis; /* sweep / chase; 0,0,0 = from the centre outwards */
    bool inward = false;
    float width = 0.5f, turns = 1, tail = 0.35f, rate = 1, blend = 0.3f, dir = 1, climb = 0;
    int layer = -1; /* height, -1 = all */
    int ease = 0;   /* spin: 0 none, 1 up, 2 down, 3 both */
    int spark[16]{};
    int spark_n = 0;
    /* place: brightest there, fading with distance */
    bool placed = false, column = false;
    Vec pos, from, to; /* now; and the way it travels */
    bool travels = false;
    float size = 1, size_to = 1, depth = 0.5f;
    std::string key; /* a roll keeps its own animation going */
    double fed = -1; /* last time the roll came in */
    double hold = 0.35;
    double kill_t = -1; /* fading out since then (scene change) */
};
std::vector<Anim> g_anims;

/* Fan and rumble voices: one-shots with an envelope, or rolls that last while they are fed. */
struct Voice
{
    std::string key, wave;
    float level = 0, level_to = 0, speed = 1;
    double t0 = 0, attack = 0, hold = 0.3, release = 0;
    std::string track; /* follow this thing's place */
    bool all = false;  /* the whole room, no side */
    float x = 0;
    float At(double t) const
    {
        const double a = t - t0;
        if(a < attack)
            return level * (float)(a / attack);
        if(a < attack + hold)
            return level;
        const float k = release > 0 ? 1.f - (float)((a - attack - hold) / release) : 0.f;
        return k > 0 ? level * k * k : 0.f;
    }
    bool Done(double t) const { return t - t0 > attack + hold + release; }
};
std::vector<Voice> g_fans, g_rumbles;
float g_fan_duty = 0, g_rumble_duty = 0; /* seconds of recent use: long busy moments get softer */

/* Bed: a dim, steady colour per height for the scene. */
struct Bed
{
    Rgb from[3], to[3];
    bool live[3]{}; /* follows the scene's background */
    float lfrom = 0, lto = 0;
    double t0 = 0, fade = 1;
};
Bed g_bed;

void BedNow(Rgb* cols, float* level)
{
    const float k = Smooth((float)((g_now - g_bed.t0) / g_bed.fade));
    for(int h = 0; h < 3; ++h)
        cols[h] = Mix(g_bed.from[h], g_bed.live[h] ? Vivid(g_bg_now) : g_bed.to[h], k);
    *level = g_bed.lfrom + (g_bed.lto - g_bed.lfrom) * k;
}

void SetBed(const Rgb* cols, const bool* live, float level, float fade)
{
    Bed b;
    BedNow(b.from, &b.lfrom);
    for(int h = 0; h < 3; ++h)
    {
        b.to[h] = cols[h];
        b.live[h] = live[h];
    }
    b.lto = level;
    b.t0 = g_now;
    b.fade = std::max(fade, 0.3f);
    g_bed = b;
}

/* A wheel that keeps turning while a roll lasts (the pinwheel): it spins up, coasts and slows
   down like the real thing. */
struct Spinner
{
    Rgb cols[kMaxCols];
    int ncols = 0;
    float blend = 0.3f;
    float angle = 0, rate = 0, target = 0; /* turns, turns per second */
    float inertia = 0.5f;
    float level = 0, max_level = 1;
    int layer = -1;
    double until = 0;
};
Spinner g_spinner;

struct Pending
{
    double when;
    Step step;
    std::string ev;
    Ctx ctx;
    float phase_len;
    double made;
};
std::vector<Pending> g_pending;

/* The last step before the lights: they follow softly, and may only turn between brighter and
   darker so many times a second (photosensitivity: at most three flashes in any second). No
   effect can get around this. */
struct SafeLight
{
    float mid[3]{}, out[3]{};
    float extreme[3]{};
    bool rising[3]{};
    double turns[4]{-9, -9, -9, -9}; /* the last times it changed direction */
};
SafeLight g_safe[kCells];
double g_last_tick = -1;
float g_master = 0; /* everything fades in and out with the game being in front */

/* The fx files' levels as light: tuned for today's RGB LEDs, which hardly show a low level. Full
   stays full; the scene's background is lifted less, so effects stand out from it. */
constexpr float kEffectLift = 0.4f;
constexpr float kBedLift = 0.7f;

constexpr float kSwing = 0.08f; /* a smaller change does not count as one */
constexpr float kSlow = 0.15f;  /* change per second once it has turned four times in a second */

Rgb MakeSafe(SafeLight& s, Rgb want, float dt)
{
    const float target[3] = {want.r, want.g, want.b};
    const bool slow = g_now - *std::min_element(s.turns, s.turns + 4) < 1.05;
    float step[3], fastest = 0;
    for(int c = 0; c < 3; ++c)
    {
        const float tau = target[c] > s.out[c] ? 0.07f : 0.16f;
        const float k = 1.f - std::exp(-dt / tau);
        s.mid[c] += (target[c] - s.mid[c]) * k;
        step[c] = (s.mid[c] - s.out[c]) * k;
        fastest = std::max(fastest, std::fabs(step[c]));
    }
    const float fit = slow && fastest > kSlow * dt ? kSlow * dt / fastest : 1.f;
    bool turned = false;
    for(int c = 0; c < 3; ++c)
    {
        s.out[c] += step[c] * fit;
        const float away = s.rising[c] ? s.extreme[c] - s.out[c] : s.out[c] - s.extreme[c];
        if(away < 0)
            s.extreme[c] = s.out[c];
        else if(away >= kSwing)
        {
            s.rising[c] = !s.rising[c];
            s.extreme[c] = s.out[c];
            turned = true;
        }
    }
    if(turned)
        *std::min_element(s.turns, s.turns + 4) = g_now;
    return {s.out[0], s.out[1], s.out[2]};
}

/* ---- Colours and places of a step ------------------------------------------------------ */

bool SelfColour(const std::string& ev, Rgb* out)
{
    std::vector<std::string> names;
    for(size_t d = ev.size(); d != std::string::npos && d > 0; d = ev.rfind('.', d - 1))
        names.push_back(ev.substr(0, d));
    for(const std::string& w : Split(ev, '.'))
        names.push_back(w);
    for(const std::string& n : names)
    {
        const std::map<std::string, Rgb>::const_iterator it = g_pal.named.find(n);
        if(it != g_pal.named.end() && Peak(it->second) > 0.12f)
        {
            *out = it->second;
            return true;
        }
    }
    return false;
}

bool OneColour(std::string s, const std::string& ev, const Ctx& ctx, Rgb* out)
{
    if(s.find('|') != std::string::npos)
    {
        const std::vector<std::string> opts = Split(s, '|');
        s = opts[Rand() % opts.size()];
    }
    if(s == "white")
        *out = {1, 1, 1};
    else if(s == "black")
        *out = {0, 0, 0};
    else if(s == "bg")
        *out = Vivid(g_bg);
    else if(s == "obj" && ctx.has_col)
        *out = Vivid(ctx.col);
    else if(s == "self" && SelfColour(ev, out))
        *out = Vivid(*out);
    else if(s[0] == '#')
        *out = Vivid(HexText(s.c_str() + 1));
    else if(g_tracks.count(s) && g_tracks[s].has_col)
        *out = Vivid(g_tracks[s].col);
    else if(g_pal.named.count(s))
        *out = Vivid(g_pal.named[s]);
    else
        return false;
    return true;
}

/* "a~b~c": the first one that is known */
Rgb Colour(const std::string& spec, const std::string& ev, const Ctx& ctx)
{
    Rgb c;
    for(const std::string& s : Split(spec.empty() ? "obj~self" : spec, '~'))
        if(!s.empty() && OneColour(s, ev, ctx, &c))
            return c;
    if(g_pal.accents.empty())
        return {1, 1, 1};
    return Vivid(g_pal.accents[(size_t)(g_accent_ix++) % g_pal.accents.size()]);
}

int Colours(const std::string& list, const std::string& ev, const Ctx& ctx, Rgb* out)
{
    int n = 0;
    if(list.empty())
        return n;
    for(const std::string& c : Split(list, ','))
        if(n < kMaxCols)
            out[n++] = Colour(c, ev, ctx);
    return n;
}

/* at (where the event is) | touch | step (left, right foot) | hook.<thing> | cells */
Vec Place(const std::string& spec, const Ctx& ctx)
{
    if(spec == "touch")
        return {g_touch.x, -1, g_touch.z};
    if(spec == "step")
        return {ctx.side * 0.7f, 0, -1};
    if(spec.rfind("hook.", 0) == 0 && g_tracks.count(spec))
        return {g_tracks[spec].x, -1, g_tracks[spec].z};
    if(spec.empty() || spec == "at" || spec.rfind("hook.", 0) == 0)
        return {ctx.x, -1, ctx.z};
    return MaskCentre(ResolveCells(spec));
}

/* ---- Running steps ----------------------------------------------------------------------- */

void RunFeel(const Step& st, const Ctx& ctx, bool rolling, const std::string& key)
{
    const bool fan = st.kind == "fan";
    std::vector<Voice>& voices = fan ? g_fans : g_rumbles;
    const float v = ctx.v;
    Voice n;
    n.level = n.level_to = Clamp01(st.N("level", 0.5f, v));
    n.wave = st.Get("wave", "amBX_thud");
    n.speed = std::clamp(st.N("speed", 1.f, v), 0.1f, 10.f);
    n.t0 = g_now;
    const std::string pan = st.Get("pan", "at");
    n.all = pan == "none" || (pan == "at" && !ctx.has_pos);
    if(pan.rfind("hook.", 0) == 0)
        n.track = pan;
    n.x = n.all ? 0.f : Place(pan, ctx).x;
    if(rolling)
    {
        n.key = key;
        n.hold = std::clamp(st.N("dur", 0.3f, v), 0.1f, 0.5f);
        n.release = fan ? 0.4 : 0.1;
        for(Voice& o : voices)
        {
            if(o.key != key)
                continue;
            n.level = o.level; /* eases over in MixVoices */
            o = n;
            return;
        }
        n.level = 0;
    }
    else if(fan)
    {
        n.attack = std::clamp(st.N("attack", 0.12f, v), 0.02f, 1.5f);
        n.hold = std::clamp(st.N("dur", 0.4f, v), 0.f, 2.f);
        n.release = std::clamp(st.N("release", 0.5f, v), 0.1f, 1.5f);
    }
    else
        n.hold = std::clamp(st.N("dur", 0.3f, v), 0.05f, 1.5f);
    voices.push_back(n);
    if(voices.size() > 12)
        voices.erase(voices.begin());
}

void RunBed(const Step& st, const std::string& ev, const Ctx& ctx)
{
    const char* keys[3] = {"top", "mid", "bottom"};
    const std::string all = st.Get("colour", "black");
    Rgb cols[3];
    bool live[3];
    for(int h = 0; h < 3; ++h)
    {
        const std::string c = st.Get(keys[h], all.c_str());
        live[h] = c == "bg";
        cols[h] = Colour(c, ev, ctx);
    }
    SetBed(cols, live, Clamp01(st.N("level", 0.2f, ctx.v)), st.N("fade", 1.f, ctx.v));
}

int Layer(const Step& st)
{
    const std::string l = st.Get("layer");
    return l == "top" ? 0 : l == "middle" ? 1 : l == "bottom" ? 2 : -1;
}

void RunSpinner(const Step& st, const std::string& ev, const Ctx& ctx)
{
    Spinner& sp = g_spinner;
    Rgb cols[kMaxCols];
    const int n = Colours(st.Get("colours"), ev, ctx, cols);
    if(n > 0)
    {
        std::copy(cols, cols + n, sp.cols);
        sp.ncols = n;
    }
    sp.target = st.N("rps", 0.5f, ctx.v) * (st.Get("dir") == "ccw" ? -1.f : 1.f);
    sp.inertia = std::max(0.05f, st.N("inertia", 0.5f, ctx.v));
    sp.max_level = Clamp01(st.N("level", 1.f, ctx.v));
    sp.blend = std::clamp(st.N("blend", 0.5f, ctx.v), 0.05f, 1.f);
    sp.layer = Layer(st);
    sp.until = g_now + st.N("hold", 0.4f, ctx.v);
}

Vec Axis(const std::string& d)
{
    return {d == "lr" ? 1.f : d == "rl" ? -1.f : 0.f, d == "away" ? 1.f : d == "toward" ? -1.f : 0.f,
            d == "up" ? 1.f : d == "down" ? -1.f : 0.f};
}

const std::map<std::string, Kind> kKinds = {
    {"flash", Kind::Flash}, {"spot", Kind::Flash},   {"ripple", Kind::Ripple},
    {"sweep", Kind::Sweep}, {"chase", Kind::Chase},  {"sparkle", Kind::Sparkle},
    {"orbit", Kind::Orbit}, {"spin", Kind::Spin},    {"cycle", Kind::Cycle}};

Anim MakeAnim(const Step& st, const std::string& ev, const Ctx& ctx)
{
    const float v = ctx.v;
    Anim a;
    a.kind = kKinds.at(st.kind);
    a.t0 = g_now;
    a.col = a.col_to = Colour(st.Get("colour"), ev, ctx);
    a.two_colour = st.Has("colour2");
    if(a.two_colour)
        a.col2 = Colour(st.Get("colour2"), ev, ctx);
    a.ncols = Colours(st.Get("colours"), ev, ctx, a.cols);
    if(a.ncols == 0)
        a.cols[a.ncols++] = a.col;
    a.level = a.level_to = Clamp01(st.N("level", 1.f, v));
    a.dur = std::max(0.25f, st.N("dur", 0.6f, v));
    a.attack = std::clamp(st.N("attack", 0.12f, v), 0.05f, (float)a.dur);
    a.mask = ResolveCells(st.Get("cells"));
    a.blend = std::clamp(st.N("blend", 0.4f, v), 0.05f, 1.f);
    a.layer = Layer(st);
    a.dir = st.Get("dir") == "ccw" ? -1.f : 1.f;
    a.width = std::clamp(st.N("width", 0.5f, v), 0.1f, 1.5f);

    /* where it is: near= / nearx= on any light, always for spot */
    a.column = st.Has("nearx");
    a.placed = st.kind == "spot" || st.Has("near") || a.column;
    a.size = a.size_to = std::max(0.3f, st.N(a.column ? "nearx" : st.Has("near") ? "near" : "size", 1.f, v));
    a.depth = std::clamp(st.N("depth", 0.5f, v), 0.001f, 1.f);
    a.pos = a.from = a.to = Place(st.Get("from"), ctx);
    a.travels = a.placed && st.Has("to");
    if(a.travels)
        a.to = Place(st.Get("to"), ctx);

    switch(a.kind)
    {
    case Kind::Ripple:
        a.origin = a.from;
        a.speed = std::max(0.5f, st.N("speed", 4.f, v));
        break;
    case Kind::Sweep:
    case Kind::Chase:
    {
        const std::string d = st.Get("dir", a.kind == Kind::Sweep ? "lr" : "up");
        a.axis = Axis(d);
        a.inward = d == "in";
        a.rate = st.N("rate", 1.f, v);
        break;
    }
    case Kind::Sparkle:
    {
        std::vector<int> pool;
        for(int i = 0; i < kCells; ++i)
            if(a.mask & (1u << i))
                pool.push_back(i);
        a.spark_n = std::clamp((int)st.N("count", 4.f, v), 1, 16);
        for(int k = 0; k < a.spark_n; ++k)
            a.spark[k] = pool[Rand() % pool.size()];
        break;
    }
    case Kind::Orbit:
        a.turns = st.N("turns", 1.f, v);
        a.tail = std::clamp(st.N("tail", 0.4f, v), 0.1f, 1.f);
        a.climb = st.N("climb", 0.f, v);
        a.rate = a.turns / (float)a.dur; /* kept when a roll extends it */
        break;
    case Kind::Spin:
    {
        const std::string e = st.Get("ease", "both");
        a.turns = st.N("turns", 1.f, v);
        a.ease = e == "up" ? 1 : e == "down" ? 2 : e == "none" ? 0 : 3;
        break;
    }
    case Kind::Cycle:
        a.turns = std::max(0.1f, st.N("loops", 1.f, v));
        break;
    case Kind::Flash:
        break;
    }
    return a;
}

/* A roll that is still showing takes over the new level, place and colour. */
bool FeedAnim(const Anim& a)
{
    for(Anim& o : g_anims)
    {
        if(o.key != a.key || o.kill_t >= 0)
            continue;
        if(o.kind == Kind::Flash ? g_now - o.fed > o.hold + o.dur : g_now - o.t0 > o.dur)
            continue;
        o.fed = g_now;
        o.level_to = a.level;
        o.col_to = a.col;
        o.to = a.to;
        o.size_to = a.size;
        if(o.kind != Kind::Flash)
            o.dur = g_now - o.t0 + std::max(a.dur, 0.6);
        return true;
    }
    return false;
}

void RunStepNow(const Step& st, const std::string& ev, const Ctx& ctx, bool rolling, const std::string& key)
{
    if(st.kind == "fan" || st.kind == "rumble")
        RunFeel(st, ctx, rolling, key);
    else if(st.kind == "bed")
        RunBed(st, ev, ctx);
    else if(st.kind == "spinner")
        RunSpinner(st, ev, ctx);
    else if(kKinds.count(st.kind))
    {
        Anim a = MakeAnim(st, ev, ctx);
        if(rolling && a.kind != Kind::Sparkle)
        {
            a.key = key;
            a.fed = g_now;
            a.hold = std::max(0.2f, st.N("hold", 0.35f, ctx.v));
            if(FeedAnim(a))
                return;
        }
        g_anims.push_back(a);
        if(g_anims.size() > 96)
            g_anims.erase(g_anims.begin());
    }
}

/* at= delays a step, repeat=/every= repeats it. */
void RunStep(const Step& st, const std::string& ev, const Ctx& ctx, bool rolling, const std::string& key)
{
    const float at = st.N("at", 0.f, ctx.v);
    const int repeat = std::clamp((int)st.N("repeat", 1.f, ctx.v), 1, 32);
    const float every = st.N("every", 0.35f, ctx.v);
    for(int k = 0; k < repeat; ++k)
    {
        const double when = g_now + at + k * every;
        if(when <= g_now + 1e-4)
            RunStepNow(st, ev, ctx, rolling, key);
        else
            g_pending.push_back({when, st, ev, ctx, g_phase_len, g_now});
    }
    if(g_pending.size() > 512)
        g_pending.erase(g_pending.begin(), g_pending.end() - 512);
}

/* The first matching light rule and the first matching feel rule run. */
void Fire(const std::string& ev, Ctx ctx, bool rolling)
{
    bool done[2] = {false, false};
    if(!rolling)
    {
        bool& left = g_side[ev];
        left = !left;
        ctx.side = left ? -1.f : 1.f;
    }
    for(size_t r = 0; r < g_rules.size() && !(done[0] && done[1]); ++r)
    {
        Rule& rule = g_rules[r];
        if(done[rule.feel] || rule.rolling != rolling || (!rule.scene.empty() && rule.scene != g_set) ||
           ctx.v < rule.vmin || ctx.v > rule.vmax || !Glob(rule.pattern.c_str(), ev.c_str()))
            continue;
        done[rule.feel] = true;
        const std::string who = rolling ? ev : std::string();
        const std::map<std::string, double>::const_iterator last = rule.last.find(who);
        if(last != rule.last.end() && g_now - last->second < rule.gap)
            continue;
        rule.last[who] = g_now;
        for(size_t k = 0; k < rule.steps.size(); ++k)
            RunStep(rule.steps[k], ev, ctx, rolling, ev + ":" + std::to_string(r) + ":" + std::to_string(k));
    }
}

/* A roll: "<ev>.start" once when it begins, then the roll itself. */
void FireRolling(const std::string& ev, const Ctx& ctx)
{
    const std::map<std::string, double>::const_iterator it = g_roll_seen.find(ev);
    if(it == g_roll_seen.end() || g_now - it->second > 0.5)
        Fire(ev + ".start", ctx, false);
    g_roll_seen[ev] = g_now;
    Fire(ev, ctx, true);
}

/* Where and in which colour an event happens: what the mod said, else the player's finger. */
Ctx Here(float v)
{
    Ctx c;
    c.v = Clamp01(v);
    if(g_now < g_at_until)
    {
        c.has_pos = true;
        c.x = g_at_x;
        c.z = g_at_z;
        g_at_until = -1;
    }
    else if(g_touch.down || g_now - g_touch.up_at < 0.15)
    {
        c.has_pos = true;
        c.x = g_touch.x;
        c.z = g_touch.z;
    }
    if(g_now < g_obj_until)
    {
        c.has_col = true;
        c.col = g_obj;
    }
    return c;
}

/* A new letter, or a new phase of one: what runs fades out instead of carrying over, and delayed
   steps are dropped. A phase keeps what only just started (its own intro). */
void NewScene(bool letter)
{
    for(Anim& a : g_anims)
        if(a.kill_t < 0 && (letter || g_now - a.t0 > 0.3))
            a.kill_t = g_now;
    g_pending.erase(std::remove_if(g_pending.begin(), g_pending.end(),
                                   [&](const Pending& p) { return letter || g_now - p.made > 0.3; }),
                    g_pending.end());
    g_spinner.until = 0;
    if(!letter)
        return;
    StopFeel();
    g_tracks.clear();
    g_roll_seen.clear();
    g_grab.clear();
    g_obj_until = g_at_until = -1;
}

void SetLetter(const std::string& name)
{
    /* the same letter again (back from a menu tab) keeps going */
    const bool scene = name.size() == 1 || name == "Title" || name == "Menu";
    if(!scene || name == g_set)
        return;
    g_pal = g_palettes[name];
    g_set = name;
    g_accent_ix = 0;
    NewScene(true);
    g_bg = g_pal.bg;
    const Rgb cols[3] = {}; /* not used: every height follows the background */
    const bool live[3] = {true, true, true};
    SetBed(cols, live, 0.2f, 1.f);
    Fire("set." + name, Ctx(), false);
}

/* ---- Working out a moment ------------------------------------------------------------------ */

/* Up, a moment at its brightest, and gently away. */
float Env(double age, double attack, double dur)
{
    if(age < 0 || age > dur)
        return 0;
    if(age < attack)
        return Smooth((float)(age / attack));
    return Smooth(1.f - (float)((age - attack) / std::max(dur - attack, 0.01)));
}

float AxisPos(const Anim& a, const Vec& c)
{
    if(a.axis.x == 0 && a.axis.y == 0 && a.axis.z == 0)
    {
        const float d = std::sqrt(c.x * c.x + c.y * c.y + c.z * c.z) / 1.733f;
        return a.inward ? 1.f - d : d;
    }
    return (c.x * a.axis.x + c.y * a.axis.y + c.z * a.axis.z + 1.f) * 0.5f;
}

/* Colour from a list at position u (0..1 around), with soft edges between neighbours. */
Rgb ListColour(const Rgb* cols, int n, float blend, float u)
{
    u -= std::floor(u);
    const float x = u * (float)n;
    const int i = (int)x % n;
    const float f = x - std::floor(x);
    if(f < 1.f - blend)
        return cols[i];
    return Mix(cols[i], cols[(i + 1) % n], (f - (1.f - blend)) / blend);
}

Rgb Average(const Rgb* cols, int n)
{
    Rgb m;
    for(int k = 0; k < n; ++k)
        m = Add(m, Scale(cols[k], 1.f / (float)n));
    return m;
}

/* Full strength near the place, so a thing between two columns lights both. */
float PlaceWeight(const Anim& a, const Vec& c)
{
    const float dx = c.x - a.pos.x, dz = a.column ? 0.f : c.z - a.pos.z;
    const float d = std::sqrt(dx * dx + dz * dz) / (a.size * 1.25f);
    return Smooth(1.15f - d) * std::pow(a.depth, std::fabs(c.y - a.pos.y));
}

/* fade in, stay, fade out */
float InOut(double age, double in, double left, double out)
{
    return Smooth((float)(age / in)) * Smooth((float)(left / out));
}

float AnimAt(const Anim& a, int i, double age, Rgb* col)
{
    if(!(a.mask & (1u << i)) || (a.layer >= 0 && i / 9 != a.layer))
        return 0;
    const Vec c = Cell(i);
    const int ring = kRingPos[i % 9];
    const double left = a.dur - age;
    if(left < 0 && a.kind != Kind::Flash && a.kind != Kind::Ripple)
        return 0;
    switch(a.kind)
    {
    case Kind::Flash:
        if(a.fed < 0)
            return Env(age, a.attack, a.dur);
        return Smooth((float)(age / a.attack)) * Env(std::max(0.0, g_now - a.fed - a.hold), 0.0, a.dur);
    case Kind::Ripple:
    {
        const float x = c.x - a.origin.x, y = c.y - a.origin.y, z = c.z - a.origin.z;
        const float d = std::sqrt(x * x + y * y + z * z);
        return Env(age - d / a.speed, a.attack, a.dur) * (1.f - 0.15f * d);
    }
    case Kind::Sweep:
    {
        const float head = (float)(age / a.dur) * (1.f + a.width * 2.f) - a.width;
        return Smooth(1.f - std::fabs(AxisPos(a, c) - head) / a.width);
    }
    case Kind::Chase:
    {
        float ph = (float)(age * a.rate) - AxisPos(a, c);
        ph -= std::floor(ph);
        return Smooth(1.f - std::min(ph, 1.f - ph) / (a.width * 0.5f)) * InOut(age, 0.2, left, 0.4);
    }
    case Kind::Sparkle:
    {
        float k = 0;
        for(int s = 0; s < a.spark_n; ++s)
            if(a.spark[s] == i)
                k = std::max(k, Env(age - a.dur * 0.5 * s / a.spark_n, a.dur * 0.15, a.dur * 0.5));
        return k;
    }
    case Kind::Orbit:
    {
        const float env = InOut(age, 0.15, left, std::min(0.5, a.dur * 0.3));
        const float head = (float)age * a.rate;
        float height = 1.f;
        if(a.climb != 0) /* the comet climbs (or falls) through the heights while it turns */
        {
            const float up = std::fmod(head * std::fabs(a.climb), 3.f) - 1.f;
            height = Smooth(1.2f - std::fabs(c.z - (a.climb > 0 ? up : -up)));
        }
        if(ring < 0)
            return 0.2f * env * height;
        float d = head - (float)ring / 8.f * a.dir;
        d -= std::floor(d);
        const float before = Smooth(1.f - (1.f - d) * 8.f); /* the head comes up softly too */
        return std::max(before, Smooth(1.f - d / a.tail)) * env * height;
    }
    case Kind::Spin:
    {
        const float x = (float)(age / a.dur);
        const float rot = a.ease == 1 ? x * x : a.ease == 2 ? 1.f - (1.f - x) * (1.f - x) : a.ease == 3 ? Smooth(x) : x;
        const float env = InOut(age, 0.2, left, 0.5);
        if(ring < 0)
        {
            *col = Average(a.cols, a.ncols);
            return 0.5f * env;
        }
        *col = ListColour(a.cols, a.ncols, a.blend, (float)ring / 8.f - rot * a.turns * a.dir);
        return env;
    }
    case Kind::Cycle:
        *col = ListColour(a.cols, a.ncols, a.blend, (float)(age / a.dur) * a.turns);
        return InOut(age, a.attack, left, 0.4);
    }
    return 0;
}

/* Overlapping effects: a cell shows the strongest one's colour (weighted by k^2, so they don't
   wash out to white), and they cover the bed by that much. */
struct Mixer
{
    Rgb sum[kCells];
    float weight[kCells]{}, cover[kCells]{};
    void Put(int i, Rgb col, float k)
    {
        k = std::min(k, 1.f);
        if(k < 0.001f) /* not seen, and k * k must not become 0 */
            return;
        sum[i] = Add(sum[i], Scale(col, k * k));
        weight[i] += k * k;
        cover[i] = std::max(cover[i], k);
    }
};

Vec Between(const Vec& a, const Vec& b, float k)
{
    return {a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.z + (b.z - a.z) * k};
}

void MoveAnim(Anim& a, float dt)
{
    if(a.fed >= 0)
    {
        const float k = 1.f - std::exp(-dt / 0.1f);
        a.level += (a.level_to - a.level) * k;
        a.col = Mix(a.col, a.col_to, k);
        a.pos = Between(a.pos, a.to, k);
        a.size += (a.size_to - a.size) * k;
    }
    else if(a.travels)
        a.pos = Between(a.from, a.to, Smooth((float)((g_now - a.t0) / (a.dur * 0.8))));
}

bool AnimOver(const Anim& a)
{
    if(a.kill_t >= 0 && g_now - a.kill_t > 0.4)
        return true;
    if(a.fed >= 0 && a.kind == Kind::Flash)
        return g_now - a.fed > a.hold + a.dur;
    return g_now - a.t0 > a.dur + (a.kind == Kind::Ripple ? 3.5 / a.speed : 0.0);
}

void MixAnims(Mixer& m, float dt)
{
    g_anims.erase(std::remove_if(g_anims.begin(), g_anims.end(), AnimOver), g_anims.end());
    for(Anim& a : g_anims)
    {
        MoveAnim(a, dt);
        const double age = g_now - a.t0;
        const float fade = a.kill_t < 0 ? 1.f : 1.f - (float)((g_now - a.kill_t) / 0.4);
        for(int i = 0; i < kCells; ++i)
        {
            Rgb col = a.two_colour ? Mix(a.col, a.col2, Clamp01((float)(age / a.dur))) : a.col;
            float k = AnimAt(a, i, age, &col) * a.level * fade;
            if(k > 0 && a.placed)
                k *= PlaceWeight(a, Cell(i));
            m.Put(i, col, k);
        }
    }
}

void MixSpinner(Mixer& m, float dt)
{
    Spinner& sp = g_spinner;
    const bool on = g_now < sp.until;
    sp.rate += ((on ? sp.target : 0.f) - sp.rate) * std::min(1.f, dt / sp.inertia);
    sp.angle += sp.rate * dt;
    sp.level += ((on ? sp.max_level : 0.f) - sp.level) * std::min(1.f, dt / (on ? 0.2f : 0.4f));
    if(sp.level < 0.01f || sp.ncols == 0)
        return;
    const Rgb hub = Average(sp.cols, sp.ncols);
    for(int i = 0; i < kCells; ++i)
    {
        if(sp.layer >= 0 && i / 9 != sp.layer)
            continue;
        const int ring = kRingPos[i % 9];
        if(ring < 0)
            m.Put(i, hub, 0.5f * sp.level);
        else
            m.Put(i, ListColour(sp.cols, sp.ncols, sp.blend, (float)ring / 8.f - sp.angle), sp.level);
    }
}

/* How much of something at x reaches a column (-1 left, 0 middle, 1 right). The middle column
   only gets what both sides get, or it would even out left and right. */
float Side(float x, float column)
{
    const float left = 1.f - 0.9f * Smooth(x / 0.8f), right = 1.f - 0.9f * Smooth(-x / 0.8f);
    return column < 0 ? left : column > 0 ? right : std::min(left, right);
}

/* The strongest voice at every spot. */
void MixVoices(std::vector<Voice>& voices, float dt, Rumble* out)
{
    voices.erase(std::remove_if(voices.begin(), voices.end(), [](const Voice& v) { return v.Done(g_now); }),
                 voices.end());
    for(Voice& v : voices)
    {
        v.level += (v.level_to - v.level) * (1.f - std::exp(-dt / 0.1f));
        const std::map<std::string, Track>::const_iterator t = g_tracks.find(v.track);
        if(t != g_tracks.end())
            v.x = t->second.x;
        const float level = v.At(g_now);
        for(int s = 0; s < kSpots; ++s)
        {
            const float l = level * (v.all ? 1.f : Side(v.x, kSpotX[s]));
            if(l > out[s].level)
                out[s] = {v.wave, l, v.speed};
        }
    }
}

/* Long busy stretches get softer, so moments stay moments. */
float Tired(float* duty, const Rumble* now, float dt, float free, float most, float cut)
{
    float peak = 0;
    for(int s = 0; s < kSpots; ++s)
        peak = std::max(peak, now[s].level);
    *duty = std::clamp(*duty + (peak > 0.05f ? dt : -0.6f * dt), 0.f, most);
    return 1.f - cut * Clamp01((*duty - free) / (most - free));
}

} // namespace

/* ---- Outside ---------------------------------------------------------------------------- */

bool LoadPalettes(const std::string& path)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if(!f)
        return false;
    std::string xml;
    char buf[8192];
    size_t n;
    while((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
        xml.append(buf, n);
    std::fclose(f);

    /* Sets are <palette name="X"> directly under the root <palette>, groups nest inside them and
       colours are <palette name=".." color="0x.."/>. */
    std::vector<std::string> open; /* names of the open elements: root, set, groups */
    size_t i = 0;
    while((i = xml.find('<', i)) != std::string::npos)
    {
        const size_t j = xml.find('>', i);
        if(j == std::string::npos)
            break;
        const std::string tag = xml.substr(i + 1, j - i - 1);
        i = j + 1;
        if(tag.rfind("/palette", 0) == 0)
        {
            if(!open.empty())
                open.pop_back();
            continue;
        }
        if(tag.rfind("palette", 0) != 0)
            continue;
        const std::string name = Attr(tag, "name"), color = Attr(tag, "color");
        if(open.size() >= 2 && !color.empty())
        {
            const Rgb c = HexText(color.c_str());
            Palette& p = g_palettes[open[1]];
            std::string full;
            for(size_t g = 2; g < open.size(); ++g)
                full += open[g] + ".";
            p.named.emplace(full + name, c);
            p.named.emplace(name, c);
            if(name == "bg")
                p.bg = c;
            else if(Luma(c) > 0.25f)
                p.accents.push_back(c);
        }
        if(tag.back() != '/')
            open.push_back(name);
    }
    return true;
}

int LoadFx(const std::string& path)
{
    if(!g_fx_files.empty() && FileTimes(g_fx_files) == g_fx_times)
        return -1;
    std::vector<Rule> rules;
    std::vector<std::string> files;
    if(!ParseFxFile(path, rules, files, 0))
        return -1;
    g_fx_times = FileTimes(files);
    g_fx_files.swap(files);
    g_rules.swap(rules);
    return (int)g_rules.size();
}

void StopFeel()
{
    g_fans.clear();
    g_rumbles.clear();
}

void Reset(double now)
{
    g_now = now;
    g_set.clear();
    g_touch = Touch();
    NewScene(true);
}

void Line(const std::string& line, double now)
{
    g_now = now;
    if(line.empty())
        return;
    const char kind = line[0];
    const std::vector<std::string> w = Split(line, ' ');
    const std::string name = w.size() > 1 ? w[1] : std::string();
    const size_t first = kind == 'T' || kind == 'X' || kind == 'A' || kind == 'D' ? 1 : 2;
    float num[3]{};
    for(size_t k = 0; k < 3 && first + k < w.size(); ++k)
    {
        const float x = (float)std::atof(w[first + k].c_str());
        num[k] = std::isfinite(x) ? x : 0.f;
    }

    switch(kind)
    {
    case 'S':
        SetLetter(name);
        break;
    case 'P':
        NewScene(false);
        g_phase_len = num[0] > 0 ? num[0] / 60.f : 1.f;
        Fire("phase." + g_set + "." + name, Ctx(), false);
        g_phase_len = 1.f;
        break;
    case 'T':
    case 'X':
        g_touch.x = std::clamp(num[0], -1.f, 1.f);
        g_touch.z = -std::clamp(num[1], -1.f, 1.f);
        g_touch.down = true;
        if(kind == 'T')
            Fire("tap", Here(1.f), false);
        break;
    case 'L':
        g_touch.down = false;
        g_touch.up_at = now;
        break;
    case 'A':
        g_at_x = std::clamp(num[0], -1.f, 1.f);
        g_at_z = -std::clamp(num[1], -1.f, 1.f);
        g_at_until = now + 0.1;
        break;
    case 'C':
        g_obj = HexText(name.c_str());
        g_obj_until = name.empty() ? -1 : now + 3.0; /* "C" alone: its colour is not known */
        break;
    case 'B':
        g_bg = HexText(name.c_str());
        break;
    case 'G':
        g_grab = name;
        Fire("grab." + name, Here(1.f), false);
        break;
    case 'U':
        if(g_grab == name)
            g_grab.clear();
        Fire("release." + name, Here(1.f), false);
        break;
    case 'D':
        FireRolling("drag." + (g_grab.empty() ? std::string("free") : g_grab), Here(num[0]));
        break;
    case 'E':
    case 'R':
    {
        const float v = w.size() > 2 ? num[0] : 1.f;
        const Ctx here = Here(v); /* uses up the place, also when nothing plays */
        if(v < kSilent)
            break;
        if(kind == 'E')
            Fire(name, here, false);
        else
            FireRolling(name, here);
        break;
    }
    case 'M':
    {
        Track& t = g_tracks[name];
        t.x = std::clamp(num[1], -1.f, 1.f);
        t.z = -std::clamp(num[2], -1.f, 1.f);
        if(w.size() > 5)
        {
            t.has_col = true;
            t.col = HexText(w[5].c_str());
        }
        Ctx c;
        c.v = Clamp01(num[0]);
        c.has_pos = true;
        c.x = t.x;
        c.z = t.z;
        c.has_col = t.has_col;
        c.col = t.col;
        FireRolling(name, c);
        break;
    }
    default:
        break;
    }
}

void Tick(double now, bool active, Output& out)
{
    g_now = now;
    const float dt = g_last_tick < 0 ? 0.02f : (float)std::clamp(now - g_last_tick, 0.0, 0.1);
    g_last_tick = now;
    out = Output();

    for(size_t k = 0; k < g_pending.size();)
    {
        if(g_pending[k].when > now)
        {
            ++k;
            continue;
        }
        const Pending p = g_pending[k];
        g_pending.erase(g_pending.begin() + (std::ptrdiff_t)k);
        g_phase_len = p.phase_len;
        RunStepNow(p.step, p.ev, p.ctx, false, std::string());
        g_phase_len = 1.f;
    }

    g_master += ((active ? 1.f : 0.f) - g_master) * std::min(1.f, dt / 0.3f);
    g_bg_now = Mix(g_bg_now, g_bg, 1.f - std::exp(-dt / 0.3f));
    Rgb bed[3];
    float bed_level;
    BedNow(bed, &bed_level);
    Mixer m;
    MixAnims(m, dt);
    MixSpinner(m, dt);
    for(int i = 0; i < kCells; ++i)
    {
        const float breath = 0.92f + 0.08f * (float)std::sin(now * 0.7 - Cell(i).x * 1.1 + (i / 9) * 0.9);
        Rgb c = Scale(bed[i / 9], breath * std::pow(bed_level, kBedLift));
        if(m.cover[i] > 0)
        {
            const float cover = std::pow(m.cover[i], kEffectLift);
            c = Add(Scale(c, 1.f - cover), Scale(m.sum[i], cover / m.weight[i]));
        }
        out.light[i] = MakeSafe(g_safe[i], Scale(c, g_master), dt);
    }

    Rumble fan[kSpots];
    MixVoices(g_fans, dt, fan);
    MixVoices(g_rumbles, dt, out.rumble);
    const float fan_k = Tired(&g_fan_duty, fan, dt, 4.f, 8.f, 0.5f);
    const float rumble_k = Tired(&g_rumble_duty, out.rumble, dt, 2.f, 6.f, 0.6f);
    for(int s = 0; s < kSpots; ++s)
    {
        out.fan[s] = active && kSpotX[s] != 0 ? std::round(fan[s].level * fan_k * 20.f) / 20.f : 0.f;
        out.rumble[s].level = active ? std::round(std::min(out.rumble[s].level * rumble_k, 0.85f) * 50.f) / 50.f : 0.f;
    }
}

} // namespace MetaEngine
