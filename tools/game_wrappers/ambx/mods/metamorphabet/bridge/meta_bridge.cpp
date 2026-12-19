// SPDX-License-Identifier: GPL-2.0-only
// Metamorphabet amBX bridge: listens for events from the game mod (127.0.0.1:37771)
// and drives lights, fans and rumble through the installed Philips amBX runtime
// (ambxrt.dll, loaded at run time from the user's own amBX install).
//
// Wire format from the mod, one line each:
//   S <set>            letter / scene set became active ("A".."Z", "Title", "Menu", "nav")
//   E <event> <value>  one-shot sound event, value 0..1
//   R <event> <value>  rolling (sustained) sound, resent every >=100 ms while it lasts
//   P <phase> <frames> a letter's animation phase began (frames at 60 fps)
//   G <Part> / U <Part> a part was grabbed / let go;  T  a press;  D <speed>  drag speed
//   C <rrggbb>         colour of the object the next event is about (e.g. the plucked flower)
//
// No screen capture: every light is an authored effect over a dim per-scene bed. Scenes hand
// over cleanly (old effects fade out, fan and rumble stop), and everything goes dark and still
// while the game is not the foreground window or not connected.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{

/* ---- amBX C interface (layout per the amBX SDK 1.0 API) ------------------------- */
/* Each object is a struct of function pointers that take the object itself. */

using amBX_RESULT = int;
using amBX_u32 = std::uint32_t;
using amBX_bool = unsigned char;
constexpr amBX_RESULT amBX_OK = 0;

struct Light;
struct Fan;
struct Rumble;
struct Engine;

#pragma pack(push, 4)
struct LightVtbl
{
    amBX_RESULT(__cdecl* release)(Light*);
    amBX_RESULT(__cdecl* setCol)(Light*, float, float, float);
    amBX_RESULT(__cdecl* getCol)(Light*, float*, float*, float*);
    amBX_RESULT(__cdecl* setFadeTime)(Light*, std::int64_t);
    void* rest[6];
};
struct FanVtbl
{
    amBX_RESULT(__cdecl* release)(Fan*);
    amBX_RESULT(__cdecl* setIntensity)(Fan*, float);
    void* rest[6];
};
struct RumbleVtbl
{
    amBX_RESULT(__cdecl* release)(Rumble*);
    amBX_RESULT(__cdecl* setRumble)(Rumble*, const char*, float, float);
    void* rest[6];
};
struct EngineVtbl
{
    amBX_RESULT(__cdecl* release)(Engine*);
    amBX_RESULT(__cdecl* createLight)(Engine*, amBX_u32, amBX_u32, Light**);
    amBX_RESULT(__cdecl* createFan)(Engine*, amBX_u32, amBX_u32, Fan**);
    amBX_RESULT(__cdecl* createRumble)(Engine*, amBX_u32, amBX_u32, Rumble**);
    void* createMovie;
    void* createEvent;
    amBX_RESULT(__cdecl* setAllEnabled)(Engine*, amBX_bool);
    amBX_RESULT(__cdecl* update)(Engine*, int);
    void* rest[3];
};
/* The SDK interface objects are the function tables themselves (no vtable pointer). */
struct Light : LightVtbl
{
    };
struct Fan : FanVtbl
{
};
struct Rumble : RumbleVtbl
{
};
struct Engine : EngineVtbl
{
};
#pragma pack(pop)

using FnCreate = amBX_RESULT(__cdecl*)(Engine**, amBX_u32, amBX_u32, const char*, const char*, void*, amBX_bool);

constexpr amBX_u32 N = 1, NE = 2, E = 4, SE = 8, S = 16, SW = 32, W = 64, NW = 128, C = 256;
constexpr amBX_u32 kEvery = 1;

/* Compass order used for lights: 0=NW 1=N 2=NE 3=W 4=C 5=E 6=SW 7=S 8=SE */
constexpr amBX_u32 kLightLoc[9] = {NW, N, NE, W, C, E, SW, S, SE};

struct Rgb
{
    float r = 0, g = 0, b = 0;
};

Rgb Hex(std::uint32_t c)
{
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
float Luma(Rgb a)
{
    return 0.3f * a.r + 0.59f * a.g + 0.11f * a.b;
}

/* ---- Palettes: read the game's own palettes.xml at run time ----------------------- */

struct Palette
{
    Rgb bg;
    std::vector<Rgb> accents;          /* bright colours of the set, in file order */
    std::map<std::string, Rgb> named;  /* every named colour (first one wins) */
};
std::map<std::string, Palette> g_palettes;

void LoadPalettes(const std::string& path)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if(!f)
    {
        std::printf("palettes: %s not found (using defaults)\n", path.c_str());
        return;
    }
    std::string xml;
    char buf[8192];
    size_t n;
    while((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
        xml.append(buf, n);
    std::fclose(f);

    /* Top-level sets are <palette name="X"> directly under <palette>; colours are
       <palette name=".." color="0x.."/>. Track depth to know the current set. */
    std::string set;
    std::vector<std::string> groups; /* nested group names inside the set */
    int depth = 0, set_depth = -1;
    size_t i = 0;
    while((i = xml.find('<', i)) != std::string::npos)
    {
        size_t j = xml.find('>', i);
        if(j == std::string::npos)
            break;
        std::string tag = xml.substr(i + 1, j - i - 1);
        i = j + 1;
        if(tag.rfind("/palette", 0) == 0)
        {
            --depth;
            if(!groups.empty() && depth >= set_depth)
                groups.pop_back();
            if(depth < set_depth)
            {
                set.clear();
                set_depth = -1;
            }
            continue;
        }
        if(tag.rfind("palette", 0) != 0)
            continue;
        bool self_close = !tag.empty() && tag.back() == '/';
        auto attr = [&](const char* key) -> std::string {
            std::string k = std::string(key) + "=\"";
            size_t p = tag.find(k);
            if(p == std::string::npos)
                return {};
            p += k.size();
            return tag.substr(p, tag.find('"', p) - p);
        };
        std::string name = attr("name"), color = attr("color");
        if(!self_close)
            ++depth;
        if(depth == 2 && !self_close && color.empty())
        {
            set = name;
            set_depth = depth;
            continue;
        }
        if(!set.empty() && !self_close && color.empty())
        {
            groups.push_back(name);
            continue;
        }
        if(set.empty() || color.empty())
            continue;
        Rgb c = Hex((std::uint32_t)std::strtoul(color.c_str(), nullptr, 16));
        Palette& p = g_palettes[set];
        std::string full;
        for(const std::string& g : groups)
            full += g + ".";
        full += name;
        if(!p.named.count(full))
            p.named[full] = c;
        if(!p.named.count(name))
            p.named[name] = c;
        if(name == "bg")
            p.bg = c;
        else if(Luma(c) > 0.25f)
            p.accents.push_back(c);
    }
    std::printf("palettes: %zu sets\n", g_palettes.size());
}

/* ---- Colour helpers ----------------------------------------------------------------- */

float Clamp01(float v)
{
    return v < 0 ? 0 : (v > 1 ? 1 : v);
}
Rgb Add(Rgb a, Rgb b)
{
    return {a.r + b.r, a.g + b.g, a.b + b.b};
}
Rgb Clamp(Rgb a)
{
    return {Clamp01(a.r), Clamp01(a.g), Clamp01(a.b)};
}
/* Push saturation and bring a colour to a target brightness (max channel). */
Rgb Vivid(Rgb c, float sat, float level)
{
    float mx = std::max({c.r, c.g, c.b});
    if(mx < 1e-4f)
        return {0, 0, 0};
    float l = Luma(c);
    Rgb s = {l + (c.r - l) * sat, l + (c.g - l) * sat, l + (c.b - l) * sat};
    s = Clamp(s);
    mx = std::max({s.r, s.g, s.b});
    return mx < 1e-4f ? s : Scale(s, level / mx);
}

/* ---- Effects file -------------------------------------------------------------------
   Text file, reloaded when it changes. Blocks start with:
     on   <pattern>     one-shot events  (E lines)
     roll <pattern>     sustained events (R lines, resent while they last)
     feel on|roll <pattern>   the same, but a separate pass for fan and rumble: an event runs
                        the first matching light block AND the first matching feel block
   Pattern: * matches any text; the first matching block wins.
   Besides sound events and phases the mod reports what the player does:
     grab.<Part> / release.<Part>   a part of the letter is grabbed / let go (on)
     tap                             any press (on)
     drag.<Part> | drag.free         dragging, v = speed (roll); Part = what is held
   Steps inside a block (key=value, any order; numbers may be "a+bv" where v = event value):
     flash   cells= colour= dur= level= attack=
     ripple  from=  colour= dur= speed= width= level=
     sweep   dir=lr|rl|up|down|out|in colour= dur= level=
     sparkle count= colour= dur= level=
     ambient colour= level= hold=           (sustained tint, mostly for roll)
     fan     level= dur=
     rumble  wave= level= speed= dur=
   cells: all top mid bottom left centre right nw n ne w c e sw s se (comma list), rand, step
   colour: accent | self | white | <palette colour name> | #rrggbb ; add "~" + name for fallback
   ---------------------------------------------------------------------------------------- */

struct Num
{
    float a = 0, b = 0; /* a + b*v */
    float Eval(float v) const { return a + b * v; }
};

float g_phase_len = 1.f; /* seconds of the phase that fired the current rule */

Num ParseNum(const std::string& s, float def)
{
    Num n;
    n.a = def;
    if(s.empty())
        return n;
    if(s.back() == 'P') /* "P", "0.5P": fraction of the current phase length */
    {
        n.a = (s.size() == 1 ? 1.f : (float)std::atof(s.c_str())) * g_phase_len;
        return n;
    }
    size_t vp = s.find('v');
    if(vp == std::string::npos)
    {
        n.a = (float)std::atof(s.c_str());
        return n;
    }
    /* forms: "0.6v", "0.2+0.6v" */
    std::string head = s.substr(0, vp);
    size_t plus = head.find_last_of("+-");
    if(plus == std::string::npos || plus == 0)
    {
        n.a = 0;
        n.b = head.empty() ? 1.f : (float)std::atof(head.c_str());
    }
    else
    {
        n.a = (float)std::atof(head.substr(0, plus).c_str());
        std::string bs = head.substr(plus);
        n.b = bs.size() == 1 ? (bs[0] == '-' ? -1.f : 1.f) : (float)std::atof(bs.c_str());
    }
    return n;
}

struct Step
{
    std::string kind;
    std::map<std::string, std::string> kv;
    std::string Get(const char* k, const char* def = "") const
    {
        auto it = kv.find(k);
        return it == kv.end() ? def : it->second;
    }
    Num N(const char* k, float def) const { return ParseNum(Get(k), def); }
};

struct Rule
{
    bool rolling = false;
    bool feel = false; /* fan/rumble pass */
    std::string pattern;
    std::string scene;          /* only in this set ("" = any), from a "scene X" line */
    float vmin = -1, vmax = 2;  /* only when the event value is in range */
    float gap = 0;              /* at most once per gap seconds (a gapped event is swallowed) */
    double last = -1e9;
    std::vector<Step> steps;
};

std::vector<Rule> g_rules;
std::string g_fx_path;
std::vector<std::string> g_fx_files; /* every file read, for reloading */

bool Glob(const char* p, const char* s)
{
    if(*p == 0)
        return *s == 0;
    if(*p == '*')
        return Glob(p + 1, s) || (*s && Glob(p, s + 1));
    return *s && (*p == *s) && Glob(p + 1, s + 1);
}

/* Reads one fx file into `rules`; "include <file>" pulls in another (relative to this one). */
bool ParseFxFile(const std::string& path, std::vector<Rule>& rules, int depth)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if(!f)
        return false;
    g_fx_files.push_back(path);
    std::string scene;
    const std::string dir = path.substr(0, path.find_last_of("\\/") + 1);
    char line[8192];
    while(std::fgets(line, sizeof(line), f))
    {
        std::string s = line;
        size_t hash = s.find('#');
        while(hash != std::string::npos && hash > 0 && s[hash - 1] == '=') /* colour=#rrggbb */
            hash = s.find('#', hash + 1);
        if(hash != std::string::npos)
        {
            /* a '#' right after ',' or '=' starts a colour, not a comment */
            size_t h = 0;
            hash = std::string::npos;
            while((h = s.find('#', h)) != std::string::npos)
            {
                if(h == 0 || (s[h - 1] != '=' && s[h - 1] != ',' && s[h - 1] != '~'))
                {
                    hash = h;
                    break;
                }
                ++h;
            }
            if(hash != std::string::npos)
                s = s.substr(0, hash);
        }
        std::vector<std::string> tok;
        size_t p = 0;
        while(p < s.size())
        {
            while(p < s.size() && std::isspace((unsigned char)s[p]))
                ++p;
            size_t q = p;
            while(q < s.size() && !std::isspace((unsigned char)s[q]))
                ++q;
            if(q > p)
                tok.push_back(s.substr(p, q - p));
            p = q;
        }
        if(tok.empty())
            continue;
        if(tok[0] == "include" && tok.size() >= 2 && depth < 4)
        {
            std::string inc = tok[1];
            if(!(inc.size() > 1 && (inc[1] == ':' || inc[0] == '\\' || inc[0] == '/')))
                inc = dir + inc;
            if(!ParseFxFile(inc, rules, depth + 1))
                std::printf("fx: include %s not found\n", inc.c_str());
            continue;
        }
        if(tok[0] == "scene" && tok.size() >= 2)
        {
            scene = tok[1] == "*" ? "" : tok[1];
            continue;
        }
        bool feel = tok[0] == "feel" && tok.size() >= 3;
        if(feel)
            tok.erase(tok.begin());
        if((tok[0] == "on" || tok[0] == "roll") && tok.size() >= 2)
        {
            Rule r;
            r.rolling = tok[0] == "roll";
            r.feel = feel;
            r.pattern = tok[1];
            r.scene = scene;
            r.gap = feel ? 0.2f : 0.f;
            for(size_t k = 2; k < tok.size(); ++k)
            {
                size_t eq = tok[k].find('=');
                if(eq == std::string::npos)
                    continue;
                std::string key = tok[k].substr(0, eq);
                float val = (float)std::atof(tok[k].c_str() + eq + 1);
                if(key == "min")
                    r.vmin = val;
                else if(key == "max")
                    r.vmax = val;
                else if(key == "gap")
                    r.gap = val;
            }
            rules.push_back(r);
            continue;
        }
        if(rules.empty())
            continue;
        Step st;
        st.kind = tok[0];
        for(size_t k = 1; k < tok.size(); ++k)
        {
            size_t eq = tok[k].find('=');
            if(eq != std::string::npos)
                st.kv[tok[k].substr(0, eq)] = tok[k].substr(eq + 1);
        }
        rules.back().steps.push_back(st);
    }
    std::fclose(f);
    return true;
}

/* Reload when the main file or any file it includes changes. */
std::vector<std::string> g_fx_watch;
std::vector<FILETIME> g_fx_watch_time;

void LoadFx(bool quiet)
{
    std::vector<std::string> watch = g_fx_files.empty() ? std::vector<std::string>{g_fx_path} : g_fx_files;
    std::vector<FILETIME> times;
    for(const std::string& w : watch)
    {
        WIN32_FILE_ATTRIBUTE_DATA fa{};
        GetFileAttributesExA(w.c_str(), GetFileExInfoStandard, &fa);
        times.push_back(fa.ftLastWriteTime);
    }
    bool changed = watch != g_fx_watch;
    for(size_t i = 0; !changed && i < times.size(); ++i)
        changed = CompareFileTime(&times[i], &g_fx_watch_time[i]) != 0;
    if(!changed)
        return;
    std::vector<Rule> rules;
    g_fx_files.clear();
    if(!ParseFxFile(g_fx_path, rules, 0))
    {
        if(!quiet)
            std::printf("fx: %s not found\n", g_fx_path.c_str());
        return;
    }
    /* remember what was read (with fresh times) so includes added later are watched too */
    g_fx_watch = g_fx_files;
    g_fx_watch_time.clear();
    for(const std::string& w : g_fx_watch)
    {
        WIN32_FILE_ATTRIBUTE_DATA fa{};
        GetFileAttributesExA(w.c_str(), GetFileExInfoStandard, &fa);
        g_fx_watch_time.push_back(fa.ftLastWriteTime);
    }
    g_rules.swap(rules);
    std::printf("fx: loaded %zu rules from %zu files\n", g_rules.size(), g_fx_files.size());
}

/* ---- The amBX cube ---------------------------------------------------------------------
   27 lights: 3 heights (top, middle, bottom) x 9 compass spots.
   Cell index = height * 9 + spot; spot 0..8 = NW N NE / W C E / SW S SE.
   x -1 left .. +1 right, y -1 front (N, the screen) .. +1 back (S), z +1 top .. -1 bottom. */

constexpr int kCells = 27;
constexpr amBX_u32 kHeightBit[3] = {2, 4, 8}; /* amBX top, middle, bottom */
constexpr float kSpotX[9] = {-1, 0, 1, -1, 0, 1, -1, 0, 1};
constexpr float kSpotY[9] = {-1, -1, -1, 0, 0, 0, 1, 1, 1};

inline float CellX(int i) { return kSpotX[i % 9]; }
inline float CellY(int i) { return kSpotY[i % 9]; }
inline float CellZ(int i) { return 1.f - (float)(i / 9); }

using Mask = std::uint32_t; /* 27 bits */
constexpr Mask kAll = (1u << kCells) - 1;

/* ---- Effect state ----------------------------------------------------------------- */

using Clock = std::chrono::steady_clock;
double Now()
{
    static const auto t0 = Clock::now();
    return std::chrono::duration<double>(Clock::now() - t0).count();
}

enum class AnimKind
{
    Flash,
    Ripple,
    Sweep,
    Sparkle,
    Orbit,
    Chase,
    Strobe,
    Spin,  /* coloured blades turning around the centre (pinwheel) */
    Cycle  /* the cells step through a list of colours */
};

constexpr int kMaxCols = 12;

struct Anim
{
    AnimKind kind = AnimKind::Flash;
    Rgb col, col2;
    bool two_colour = false;
    Rgb cols[kMaxCols];
    int ncols = 0;
    Mask mask = kAll;
    double t0 = 0, dur = 0.4, attack = 0.03;
    float level = 1;
    float ox = 0, oy = 0, oz = 0, speed = 3; /* ripple origin */
    float dx = 1, dy = 0, dz = 0;            /* sweep / chase axis; (0,0,0) = out */
    bool inward = false;
    float width = 0.5f;
    float turns = 1, tail = 0.35f;
    int layer = -1;                          /* orbit / spin height, -1 = all */
    float rate = 8;
    float blend = 0.3f;                      /* spin / cycle: soft edge between colours */
    int ease = 0;                            /* spin: 0 none, 1 spin up, 2 spin down, 3 both */
    int sparkle_cells[16]{};
    int sparkle_n = 0;
    std::string key; /* rolling sounds extend the animation with the same key */
    double kill_t = -1; /* scene handover: fading out since this time */
};

struct Curve
{
    double t0 = 0, step = 0.05;
    std::vector<float> v;
    float level = 1;
    std::string wave;
    float speed = 1;
    float At(double t) const
    {
        double x = (t - t0) / step;
        if(x < 0 || v.empty() || x >= (double)v.size())
            return 0;
        size_t i = (size_t)x;
        float f = (float)(x - (double)i);
        float a = v[i], b = i + 1 < v.size() ? v[i + 1] : 0.f;
        return (a + (b - a) * f) * level;
    }
    bool Done(double t) const { return t - t0 > step * (double)v.size(); }
};

std::mutex g_mx;
Palette g_pal;
std::string g_set;
std::vector<Anim> g_anims;
std::vector<Curve> g_fan_curves, g_rumble_curves;
/* Fan: one-shot gusts (attack, hold, release) plus a short hold while a drag lasts. */
struct Gust
{
    double t0;
    float level;
    double attack, hold, release;
    float At(double t) const
    {
        double a = t - t0;
        if(a < 0)
            return 0;
        if(a < attack)
            return level * (float)(a / attack);
        a -= attack;
        if(a < hold)
            return level;
        a -= hold;
        if(a < release)
        {
            float k = 1.f - (float)(a / release);
            return level * k * k;
        }
        return 0;
    }
    bool Done(double t) const { return t - t0 > attack + hold + release; }
};
std::vector<Gust> g_gusts;
float g_fan_hold = 0;
double g_fan_hold_until = 0;
/* Rumble: one-shot hits (a wave for a short time) */
std::string g_rumble_wave;
float g_rumble_int = 0, g_rumble_speed = 1;
double g_rumble_until = 0;
/* fatigue: seconds of recent fan / rumble use, so busy moments don't drone on */
float g_fan_duty = 0, g_rumble_duty = 0;
Rgb g_tint;
float g_tint_level = 0;
double g_tint_until = 0;
/* the colour of the object the next event is about (C line) */
Rgb g_obj;
double g_obj_until = 0;

/* Bed: a dim, steady colour per height for the current scene, crossfaded on change. */
struct Bed
{
    Rgb from[3], to[3];
    float lfrom = 0, lto = 0;
    double t0 = 0, fade = 1;
    float K(double t) const
    {
        float x = (float)std::clamp((t - t0) / std::max(fade, 0.01), 0.0, 1.0);
        return x * x * (3.f - 2.f * x);
    }
    void Get(double t, Rgb* out, float* lvl) const
    {
        float k = K(t);
        for(int h = 0; h < 3; ++h)
            out[h] = Mix(from[h], to[h], k);
        *lvl = lfrom + (lto - lfrom) * k;
    }
    void Set(double t, const Rgb* cols, float level, float f)
    {
        Rgb cur[3];
        float l;
        Get(t, cur, &l);
        for(int h = 0; h < 3; ++h)
        {
            /* fade through the new colour at the old brightness, not through grey */
            from[h] = l > 0.001f ? cur[h] : cols[h];
            to[h] = cols[h];
        }
        lfrom = l;
        lto = level;
        t0 = t;
        fade = f;
    }
};
Bed g_bed;
int g_accent_ix = 0;
int g_step_ix = 0;
unsigned g_rand = 12345;
std::map<std::string, double> g_roll_seen;

/* A wheel that keeps turning while a rolling sound lasts (the pinwheel): its speed eases
   toward the sound's loudness, so it spins up, coasts and slows down like the real thing. */
struct Spinner
{
    Rgb cols[12];
    int ncols = 0;
    float blend = 0.3f;
    double angle = 0;     /* turns */
    float rate = 0;       /* turns per second now */
    float target = 0;     /* turns per second wanted */
    float inertia = 0.5f; /* seconds to reach the target */
    float level = 0;      /* fades in and out */
    float max_level = 1;
    int layer = -1;
    float dir = 1;
    double until = 0;
};
Spinner g_spinner;

struct Pending
{
    double when;
    Step step;
    std::string ev;
    float v;
    bool rolling;
    float phase_len;
    double made;
};
std::vector<Pending> g_pending;

unsigned Rand()
{
    g_rand = g_rand * 1103515245u + 12345u;
    return (g_rand >> 16) & 0x7FFF;
}

Rgb NextAccent()
{
    if(g_pal.accents.empty())
        return {1, 1, 1};
    return g_pal.accents[(g_accent_ix++) % g_pal.accents.size()];
}

bool SelfColour(const std::string& ev, Rgb* out)
{
    for(std::string pre = ev; !pre.empty();)
    {
        auto it = g_pal.named.find(pre);
        if(it != g_pal.named.end() && std::max({it->second.r, it->second.g, it->second.b}) > 0.12f)
        {
            *out = it->second;
            return true;
        }
        size_t d = pre.rfind('.');
        if(d == std::string::npos)
            break;
        pre = pre.substr(0, d);
    }
    size_t p = 0;
    while(p < ev.size())
    {
        size_t q = ev.find('.', p);
        std::string w = ev.substr(p, q == std::string::npos ? std::string::npos : q - p);
        auto it = g_pal.named.find(w);
        if(it != g_pal.named.end() && std::max({it->second.r, it->second.g, it->second.b}) > 0.12f)
        {
            *out = it->second;
            return true;
        }
        if(q == std::string::npos)
            break;
        p = q + 1;
    }
    return false;
}

Rgb ResolveColour(const std::string& spec_in, const std::string& ev)
{
    std::string spec = spec_in.empty() ? "self" : spec_in;
    std::string fallback = "accent";
    size_t tilde = spec.find('~');
    if(tilde != std::string::npos)
    {
        fallback = spec.substr(tilde + 1);
        spec = spec.substr(0, tilde);
    }
    for(int pass = 0; pass < 2; ++pass)
    {
        std::string s = pass == 0 ? spec : fallback;
        if(s.find('|') != std::string::npos) /* a|b|c: one of them at random */
        {
            std::vector<std::string> opts;
            size_t p = 0, q;
            while((q = s.find('|', p)) != std::string::npos)
            {
                opts.push_back(s.substr(p, q - p));
                p = q + 1;
            }
            opts.push_back(s.substr(p));
            s = opts[Rand() % opts.size()];
        }
        if(s == "white")
            return {1, 1, 1};
        if(s == "black" || s == "off")
            return {0, 0, 0};
        if(s == "accent")
            return Vivid(NextAccent(), 1.3f, 1.f);
        if(s == "obj")
        {
            if(Now() < g_obj_until)
                return Vivid(g_obj, 1.3f, 1.f);
            continue;
        }
        if(s == "self")
        {
            Rgb c;
            if(SelfColour(ev, &c))
                return Vivid(c, 1.3f, 1.f);
            continue;
        }
        if(!s.empty() && s[0] == '#')
            return Hex((std::uint32_t)std::strtoul(s.c_str() + 1, nullptr, 16));
        auto it = g_pal.named.find(s);
        if(it != g_pal.named.end())
            return Vivid(it->second, 1.3f, 1.f);
    }
    return Vivid(NextAccent(), 1.3f, 1.f);
}

/* Cells: comma = union, "+" = intersection.  Words:
   all | top middle bottom (heights) | front centre back (rows) | left mid right (columns)
   ring (all but the centre column) | core (centre column) | nw n ne w c e sw s se (spots)
   rand | step (alternating back feet, bottom) */
Mask WordMask(const std::string& w)
{
    auto spot = [](int s) {
        Mask m = 0;
        for(int h = 0; h < 3; ++h)
            m |= 1u << (h * 9 + s);
        return m;
    };
    auto by = [](auto pred) {
        Mask m = 0;
        for(int i = 0; i < kCells; ++i)
            if(pred(i))
                m |= 1u << i;
        return m;
    };
    if(w == "all" || w.empty())
        return kAll;
    if(w == "top")
        return by([](int i) { return i / 9 == 0; });
    if(w == "middle")
        return by([](int i) { return i / 9 == 1; });
    if(w == "bottom")
        return by([](int i) { return i / 9 == 2; });
    if(w == "front")
        return by([](int i) { return CellY(i) < 0; });
    if(w == "centre" || w == "center")
        return by([](int i) { return CellY(i) == 0; });
    if(w == "back")
        return by([](int i) { return CellY(i) > 0; });
    if(w == "left")
        return by([](int i) { return CellX(i) < 0; });
    if(w == "mid")
        return by([](int i) { return CellX(i) == 0; });
    if(w == "right")
        return by([](int i) { return CellX(i) > 0; });
    if(w == "ring")
        return by([](int i) { return i % 9 != 4; });
    if(w == "core")
        return spot(4);
    if(w == "rand")
        return 1u << (Rand() % kCells);
    if(w == "step")
        return (g_step_ix++ % 2) ? (1u << (18 + 6)) | (1u << (18 + 3)) : (1u << (18 + 8)) | (1u << (18 + 5));
    static const char* spots[9] = {"nw", "n", "ne", "w", "c", "e", "sw", "s", "se"};
    for(int s = 0; s < 9; ++s)
        if(w == spots[s])
            return spot(s);
    return 0;
}

Mask ResolveCells(const std::string& spec)
{
    if(spec.empty())
        return kAll;
    Mask m = 0;
    size_t p = 0;
    while(p <= spec.size())
    {
        size_t q = spec.find(',', p);
        std::string term = spec.substr(p, q == std::string::npos ? std::string::npos : q - p);
        Mask t = kAll;
        size_t a = 0;
        while(a <= term.size())
        {
            size_t b = term.find('+', a);
            t &= WordMask(term.substr(a, b == std::string::npos ? std::string::npos : b - a));
            if(b == std::string::npos)
                break;
            a = b + 1;
        }
        m |= t;
        if(q == std::string::npos)
            break;
        p = q + 1;
    }
    return m ? m : kAll;
}

void MaskCentre(Mask m, float* x, float* y, float* z)
{
    float sx = 0, sy = 0, sz = 0;
    int n = 0;
    for(int i = 0; i < kCells; ++i)
        if(m & (1u << i))
        {
            sx += CellX(i);
            sy += CellY(i);
            sz += CellZ(i);
            ++n;
        }
    *x = n ? sx / n : 0;
    *y = n ? sy / n : 0;
    *z = n ? sz / n : 0;
}

std::vector<float> ParseCurve(const std::string& s)
{
    std::vector<float> v;
    size_t p = 0;
    while(p < s.size())
    {
        size_t q = s.find(',', p);
        v.push_back(Clamp01((float)std::atof(s.substr(p, q == std::string::npos ? std::string::npos : q - p).c_str())));
        if(q == std::string::npos)
            break;
        p = q + 1;
    }
    return v;
}

/* "colours=#ff0000,#00ff00,grass" -> up to kMaxCols colours */
int ParseColours(const std::string& s, const std::string& ev, Rgb* out)
{
    int n = 0;
    size_t p = 0;
    while(p < s.size() && n < kMaxCols)
    {
        size_t q = s.find(',', p);
        std::string c = s.substr(p, q == std::string::npos ? std::string::npos : q - p);
        if(!c.empty())
            out[n++] = ResolveColour(c, ev);
        if(q == std::string::npos)
            break;
        p = q + 1;
    }
    return n;
}

void PushAnim(const Anim& a)
{
    /* a rolling sound keeps its animation going instead of restarting it */
    if(!a.key.empty())
        for(Anim& o : g_anims)
            if(o.key == a.key && a.t0 - o.t0 < o.dur)
            {
                o.dur = (a.t0 - o.t0) + a.dur;
                o.level = a.level;
                return;
            }
    g_anims.push_back(a);
    if(g_anims.size() > 96)
        g_anims.erase(g_anims.begin());
}

void RunStepNow(const Step& st, const std::string& ev, float v, bool rolling, const void* id = nullptr);

/* at= delays a step, repeat=/every= repeats it. */
void RunStep(const Step& st, const std::string& ev, float v, bool rolling)
{
    const double t = Now();
    const float at = st.N("at", 0.f).Eval(v);
    const int repeat = std::clamp((int)st.N("repeat", 1.f).Eval(v), 1, 64);
    const float every = st.N("every", 0.25f).Eval(v);
    for(int k = 0; k < repeat; ++k)
    {
        double when = t + at + k * every;
        if(when <= t + 1e-4)
            RunStepNow(st, ev, v, rolling, &st);
        else
            g_pending.push_back({when, st, ev, v, rolling, g_phase_len, t});
    }
    if(g_pending.size() > 512)
        g_pending.erase(g_pending.begin(), g_pending.begin() + (g_pending.size() - 512));
}

void RunStepNow(const Step& st, const std::string& ev, float v, bool rolling, const void* id)
{
    const double t = Now();
    if(st.kind == "fan" || st.kind == "rumble")
    {
        const bool fan = st.kind == "fan";
        float lvl = Clamp01(st.N("level", 0.5f).Eval(v));
        std::string curve = st.Get("curve");
        if(!curve.empty())
        {
            Curve c;
            c.t0 = t;
            c.step = std::max(0.01f, st.N("step", 0.05f).Eval(v));
            c.v = ParseCurve(curve);
            c.level = lvl;
            c.wave = st.Get("wave", "amBX_thud");
            c.speed = std::clamp(st.N("speed", 1.f).Eval(v), 0.1f, 10.f);
            (fan ? g_fan_curves : g_rumble_curves).push_back(c);
            return;
        }
        if(fan)
        {
            if(rolling) /* only while the event keeps coming (a drag): stops ~0.3 s after */
            {
                g_fan_hold = std::max(g_fan_hold, lvl);
                g_fan_hold_until = std::max(g_fan_hold_until, t + std::min(0.5f, st.N("dur", 0.3f).Eval(v)));
            }
            else
            {
                Gust gu;
                gu.t0 = t;
                gu.level = lvl;
                gu.attack = std::clamp(st.N("attack", 0.12f).Eval(v), 0.02f, 1.f);
                gu.hold = std::clamp(st.N("dur", 0.4f).Eval(v), 0.f, 2.f);
                gu.release = std::clamp(st.N("release", 0.5f).Eval(v), 0.1f, 1.5f);
                g_gusts.push_back(gu);
                if(g_gusts.size() > 16)
                    g_gusts.erase(g_gusts.begin());
            }
            return;
        }
        const double dur = std::min(rolling ? 0.4f : 1.5f, st.N("dur", rolling ? 0.25f : 0.3f).Eval(v));
        if(lvl >= g_rumble_int || t > g_rumble_until)
        {
            g_rumble_wave = st.Get("wave", "amBX_thud");
            g_rumble_int = lvl;
            g_rumble_speed = std::clamp(st.N("speed", 1.f).Eval(v), 0.1f, 10.f);
        }
        g_rumble_until = std::max(g_rumble_until, t + dur);
        return;
    }
    if(st.kind == "ambient")
    {
        g_tint = ResolveColour(st.Get("colour", st.Get("color").c_str()), ev);
        g_tint_level = Clamp01(st.N("level", 0.6f).Eval(v));
        g_tint_until = t + st.N("hold", rolling ? 0.6f : 2.f).Eval(v);
        return;
    }
    if(st.kind == "bed") /* bed top= mid= bottom= (or colour= for all) level= fade= */
    {
        std::string all = st.Get("colour", st.Get("color", "").c_str());
        const char* keys[3] = {"top", "mid", "bottom"};
        Rgb cols[3];
        for(int h = 0; h < 3; ++h)
        {
            std::string c = st.Get(keys[h], all.c_str());
            cols[h] = c.empty() ? Rgb{} : ResolveColour(c, ev);
        }
        g_bed.Set(t, cols, Clamp01(st.N("level", 0.16f).Eval(v)), std::max(0.05f, st.N("fade", 1.f).Eval(v)));
        return;
    }
    if(st.kind == "screen") /* old files: ignored (no screen capture any more) */
        return;
    if(st.kind == "spinner")
    {
        Spinner& sp = g_spinner;
        if(t > sp.until && sp.level <= 0.01f)
            sp.angle = 0;
        Rgb cols[kMaxCols];
        int n = ParseColours(st.Get("colours"), ev, cols);
        if(n > 0)
        {
            std::copy(cols, cols + n, sp.cols);
            sp.ncols = n;
        }
        sp.target = st.N("rps", 1.f).Eval(v);
        sp.inertia = std::max(0.05f, st.N("inertia", 0.5f).Eval(v));
        sp.max_level = Clamp01(st.N("level", 1.f).Eval(v));
        sp.blend = std::clamp(st.N("blend", 0.3f).Eval(v), 0.f, 1.f);
        std::string layer = st.Get("layer", "all");
        sp.layer = layer == "top" ? 0 : layer == "middle" ? 1 : layer == "bottom" ? 2 : -1;
        sp.dir = st.Get("dir", "cw") == "ccw" ? -1.f : 1.f;
        sp.until = t + st.N("hold", 0.4f).Eval(v);
        return;
    }
    if(st.kind == "clear") /* drop running light effects (e.g. when a scene ends) */
    {
        g_spinner.until = 0;
        g_anims.clear();
        return;
    }

    Anim a;
    a.t0 = t;
    if(rolling && id && st.kind != "sparkle" && st.kind != "flash")
    {
        char k[32];
        std::snprintf(k, sizeof(k), "%p", id);
        a.key = ev + k;
    }
    a.col = ResolveColour(st.Get("colour", st.Get("color").c_str()), ev);
    if(!st.Get("colour2").empty())
    {
        a.col2 = ResolveColour(st.Get("colour2"), ev);
        a.two_colour = true;
    }
    a.ncols = ParseColours(st.Get("colours"), ev, a.cols);
    a.level = Clamp01(st.N("level", 1.f).Eval(v));
    a.dur = std::max(0.05f, st.N("dur", 0.5f).Eval(v));
    a.attack = std::max(0.f, st.N("attack", 0.03f).Eval(v));
    a.mask = ResolveCells(st.Get("cells"));
    a.blend = std::clamp(st.N("blend", 0.3f).Eval(v), 0.f, 1.f);
    std::string layer = st.Get("layer", "all");
    a.layer = layer == "top" ? 0 : layer == "middle" ? 1 : layer == "bottom" ? 2 : -1;
    auto axis = [&](const std::string& d) {
        a.dx = d == "lr" ? 1.f : d == "rl" ? -1.f : 0.f;
        a.dy = d == "away" ? 1.f : d == "toward" ? -1.f : 0.f; /* front (screen) -> back */
        a.dz = d == "up" ? 1.f : d == "down" ? -1.f : 0.f;
        a.inward = d == "in";
    };
    if(st.kind == "flash")
        a.kind = AnimKind::Flash;
    else if(st.kind == "ripple")
    {
        a.kind = AnimKind::Ripple;
        MaskCentre(ResolveCells(st.Get("from", "core+middle")), &a.ox, &a.oy, &a.oz);
        a.speed = st.N("speed", 4.f).Eval(v);
    }
    else if(st.kind == "sweep")
    {
        a.kind = AnimKind::Sweep;
        axis(st.Get("dir", "lr"));
        a.width = std::clamp(st.N("width", 0.45f).Eval(v), 0.1f, 1.f);
    }
    else if(st.kind == "chase")
    {
        a.kind = AnimKind::Chase;
        axis(st.Get("dir", "up"));
        a.rate = st.N("rate", 1.5f).Eval(v);
        a.width = std::clamp(st.N("width", 0.35f).Eval(v), 0.1f, 1.f);
    }
    else if(st.kind == "sparkle")
    {
        a.kind = AnimKind::Sparkle;
        a.sparkle_n = std::clamp((int)st.N("count", 4.f).Eval(v), 1, 16);
        std::vector<int> pool;
        for(int i = 0; i < kCells; ++i)
            if(a.mask & (1u << i))
                pool.push_back(i);
        for(int k = 0; k < a.sparkle_n && !pool.empty(); ++k)
            a.sparkle_cells[k] = pool[Rand() % pool.size()];
    }
    else if(st.kind == "orbit")
    {
        a.kind = AnimKind::Orbit;
        a.turns = st.N("turns", 1.f).Eval(v);
        a.tail = std::clamp(st.N("tail", 0.35f).Eval(v), 0.05f, 1.f);
        a.dx = st.Get("dir", "cw") == "ccw" ? -1.f : 1.f;
        a.dz = st.N("climb", 0.f).Eval(v);
        a.rate = a.turns / (float)a.dur; /* turns per second, kept when a roll extends it */
    }
    else if(st.kind == "strobe")
    {
        a.kind = AnimKind::Strobe;
        a.rate = st.N("rate", 8.f).Eval(v);
    }
    else if(st.kind == "spin")
    {
        a.kind = AnimKind::Spin;
        if(a.ncols == 0)
            a.cols[a.ncols++] = a.col;
        a.turns = st.N("turns", 2.f).Eval(v);
        a.dx = st.Get("dir", "cw") == "ccw" ? -1.f : 1.f;
        std::string e = st.Get("ease", "both");
        a.ease = e == "up" ? 1 : e == "down" ? 2 : e == "none" ? 0 : 3;
        if(st.Get("cells").empty())
            a.mask = ResolveCells("ring");
    }
    else if(st.kind == "cycle")
    {
        a.kind = AnimKind::Cycle;
        if(a.ncols == 0)
            a.cols[a.ncols++] = a.col;
        a.turns = std::max(0.1f, st.N("loops", 1.f).Eval(v));
    }
    else
        return;
    PushAnim(a);
}

void Fire(const std::string& ev, float v, bool rolling)
{
    bool done[2] = {false, false}; /* light pass, feel pass */
    const double t = Now();
    for(Rule& r : g_rules)
    {
        if(done[r.feel] || r.rolling != rolling || (!r.scene.empty() && r.scene != g_set) || v < r.vmin ||
           v > r.vmax || !Glob(r.pattern.c_str(), ev.c_str()))
            continue;
        done[r.feel] = true;
        if(t - r.last < r.gap)
        {
            if(done[0] && done[1])
                return;
            continue;
        }
        r.last = t;
        for(const Step& st : r.steps)
            RunStep(st, ev, v, rolling);
        if(done[0] && done[1])
            return;
    }
}

/* Fan and rumble stop at once (scene change, focus lost, game gone). */
void StopFeel()
{
    g_gusts.clear();
    g_fan_curves.clear();
    g_rumble_curves.clear();
    g_fan_hold = 0;
    g_fan_hold_until = 0;
    g_rumble_until = 0;
    g_rumble_int = 0;
}

/* A new scene (letter) or a new phase of one: running effects fade out quickly instead of
   carrying over; delayed steps of the old scene are dropped. A phase keeps effects that only
   just started (the phase's own intro fires in the same moment). */
void NewScene(bool letter)
{
    const double t = Now();
    for(Anim& a : g_anims)
        if(a.kill_t < 0 && (letter || t - a.t0 > 0.3))
            a.kill_t = t;
    for(size_t k = 0; k < g_pending.size();)
        if(letter || t - g_pending[k].made > 0.3)
            g_pending.erase(g_pending.begin() + k);
        else
            ++k;
    g_spinner.until = 0;
    g_tint_until = std::min(g_tint_until, t + 0.3);
    if(letter)
        StopFeel();
    else
    {
        g_fan_hold = 0;
        g_rumble_until = std::min(g_rumble_until, t + 0.1);
    }
}

/* What the player is holding, from the mod's G/U lines ("" = nothing). */
std::string g_grab;

/* A sustained event: fire "<ev>.start" once when it begins, then the rolling rule. */
void FireRolling(const std::string& ev, float v)
{
    double t = Now();
    auto it = g_roll_seen.find(ev);
    if(it == g_roll_seen.end() || t - it->second > 0.5)
        Fire(ev + ".start", v, false);
    g_roll_seen[ev] = t;
    Fire(ev, v, true);
}

FILE* g_log = nullptr;

void OnLine(const std::string& line)
{
    if(line.empty() || (line.size() < 3 && line[0] != 'T'))
        return;
    if(g_log)
    {
        std::fprintf(g_log, "%.3f %s\n", Now(), line.c_str());
        std::fflush(g_log);
    }
    std::lock_guard<std::mutex> lock(g_mx);
    if(line[0] == 'T') /* a press anywhere */
    {
        Fire("tap", 1.f, false);
        return;
    }
    const char kind = line[0];
    std::string rest = line.substr(2);
    if(kind == 'S')
    {
        auto it = g_palettes.find(rest);
        if(it != g_palettes.end() && (rest.size() == 1 || rest == "Title" || rest == "Menu"))
        {
            if(rest == g_set)
                return; /* the same letter again (returning from a nav tab): keep it going */
            g_pal = it->second;
            g_set = rest;
            g_grab.clear();
            g_accent_ix = 0;
            NewScene(true);
            {
                /* default bed from the palette; a set.<letter> rule usually sets its own */
                Rgb face = g_pal.named.count("letter.face") ? g_pal.named["letter.face"]
                           : g_pal.accents.empty() ? Rgb{0.3f, 0.3f, 0.3f} : g_pal.accents[0];
                Rgb cols[3] = {Vivid(g_pal.bg, 1.2f, 1.f), Vivid(face, 1.2f, 1.f), Vivid(g_pal.bg, 1.2f, 1.f)};
                g_bed.Set(Now(), cols, 0.12f, 0.8f);
            }
            std::printf("set %s\n", rest.c_str());
            Fire("set." + rest, 1.f, false);
        }
        return;
    }
    size_t sp = rest.rfind(' ');
    if(kind == 'P')
    {
        std::string name = sp == std::string::npos ? rest : rest.substr(0, sp);
        float frames = sp == std::string::npos ? 0.f : (float)std::atof(rest.c_str() + sp + 1);
        g_phase_len = (frames > 0 && std::isfinite(frames)) ? frames / 60.f : 1.f;
        NewScene(false);
        Fire("phase." + g_set + "." + name, 1.f, false);
        g_phase_len = 1.f;
        return;
    }
    if(kind == 'C') /* colour of the object the next event is about */
    {
        g_obj = Hex((std::uint32_t)std::strtoul(rest.c_str(), nullptr, 16));
        g_obj_until = Now() + 3.0;
        return;
    }
    if(kind == 'G' || kind == 'U') /* grabbed / let go of a part: G <Part> */
    {
        if(kind == 'G')
            g_grab = rest;
        else if(g_grab == rest)
            g_grab.clear();
        Fire((kind == 'G' ? "grab." : "release.") + rest, 1.f, false);
        return;
    }
    if(kind == 'D') /* drag speed while the button is held */
    {
        float v = Clamp01((float)std::atof(rest.c_str()));
        FireRolling("drag." + (g_grab.empty() ? std::string("free") : g_grab), v);
        return;
    }
    std::string ev = sp == std::string::npos ? rest : rest.substr(0, sp);
    float v = sp == std::string::npos ? 1.f : (float)std::atof(rest.c_str() + sp + 1);
    v = Clamp01(v);
    if(kind == 'E')
        Fire(ev, v > 0 ? v : 1.f, false);
    else if(kind == 'R')
        FireRolling(ev, v);
}

/* ---- The game window: lights and feel only run while it is in front ---------------- */

std::atomic<bool> g_connected{false};

HWND FindGameWindow()
{
    static HWND cached = nullptr;
    if(cached && IsWindow(cached) && IsWindowVisible(cached))
        return cached;
    cached = nullptr;
    EnumWindows(
        [](HWND h, LPARAM) -> BOOL {
            if(!IsWindowVisible(h) || GetWindow(h, GW_OWNER))
                return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if(!ph)
                return TRUE;
            char img[MAX_PATH]{};
            DWORD n = MAX_PATH;
            BOOL ok = QueryFullProcessImageNameA(ph, 0, img, &n);
            CloseHandle(ph);
            const char* base = std::strrchr(img, '\\');
            base = base ? base + 1 : img;
            RECT r;
            GetClientRect(h, &r);
            if(ok && _stricmp(base, "Metamorphabet.exe") == 0 && r.right - r.left > 200)
            {
                cached = h;
                return FALSE;
            }
            return TRUE;
        },
        0);
    return cached;
}

bool GameInFront()
{
    HWND h = FindGameWindow();
    if(!h || IsIconic(h))
        return false;
    DWORD gp = 0, fp = 0;
    GetWindowThreadProcessId(h, &gp);
    GetWindowThreadProcessId(GetForegroundWindow(), &fp);
    return gp == fp;
}

/* ---- Output loop ---------------------------------------------------------------- */

std::atomic<bool> g_quit{false};

BOOL WINAPI OnCtrl(DWORD)
{
    g_quit = true;
    return TRUE;
}

float Env(double age, double attack, double dur)
{
    if(age < 0 || age > dur)
        return 0;
    if(age < attack)
        return (float)(age / std::max(attack, 1e-3));
    float k = (float)(1.0 - (age - attack) / std::max(dur - attack, 1e-3));
    return k * k;
}

/* Background: the scene bed, one colour per height, breathing very slightly. */
void Background(double t, Rgb* out)
{
    Rgb layer[3];
    float lvl;
    g_bed.Get(t, layer, &lvl);
    for(int i = 0; i < kCells; ++i)
    {
        float wave = 0.9f + 0.1f * (float)std::sin(t * 0.7 - CellX(i) * 1.1 + (i / 9) * 0.9);
        out[i] = Scale(layer[i / 9], wave * lvl);
    }
    if(t < g_tint_until)
    {
        float k = g_tint_level * (float)std::min(1.0, (g_tint_until - t) / 0.4);
        for(int i = 0; i < kCells; ++i)
            out[i] = Mix(out[i], Scale(g_tint, 0.8f), k);
    }
}

float AxisPos(const Anim& a, int i)
{
    if(a.dx == 0 && a.dy == 0 && a.dz == 0)
    {
        float d = std::sqrt(CellX(i) * CellX(i) + CellY(i) * CellY(i) + CellZ(i) * CellZ(i)) / 1.733f;
        return a.inward ? 1.f - d : d;
    }
    return (CellX(i) * a.dx + CellY(i) * a.dy + CellZ(i) * a.dz + 1.f) * 0.5f;
}

/* Colour from a list at position u (0..1 around), with soft edges between neighbours. */
Rgb ListColour(const Anim& a, float u)
{
    u -= std::floor(u);
    float x = u * (float)a.ncols;
    int i = (int)x % a.ncols;
    float f = x - std::floor(x);
    if(a.blend <= 0.f || f < 1.f - a.blend)
        return a.cols[i];
    return Mix(a.cols[i], a.cols[(i + 1) % a.ncols], (f - (1.f - a.blend)) / a.blend);
}

/* Clockwise position around the ring seen from above, 0..1 starting at N. */
constexpr int kRingPos[9] = {7, 0, 1, 6, -1, 2, 5, 4, 3};

float AnimAt(const Anim& a, int i, double age, Rgb* col)
{
    if(!(a.mask & (1u << i)))
        return 0;
    switch(a.kind)
    {
    case AnimKind::Flash:
        return Env(age, a.attack, a.dur);
    case AnimKind::Ripple:
    {
        float d = std::sqrt((CellX(i) - a.ox) * (CellX(i) - a.ox) + (CellY(i) - a.oy) * (CellY(i) - a.oy) +
                            (CellZ(i) - a.oz) * (CellZ(i) - a.oz));
        return Env(age - d / std::max(a.speed, 0.1f), a.attack, a.dur) * (1.f - 0.2f * d / 3.5f);
    }
    case AnimKind::Sweep:
    {
        float head = (float)(age / a.dur) * (1.f + a.width) - a.width * 0.5f;
        float d = std::fabs(AxisPos(a, i) - head) / a.width;
        float env = age < a.dur ? 1.f : 0.f;
        return d < 1.f ? (1.f - d) * (1.f - d) * env : 0.f;
    }
    case AnimKind::Chase:
    {
        if(age > a.dur)
            return 0;
        float ph = (float)(age * a.rate) - AxisPos(a, i);
        ph -= std::floor(ph);
        float d = std::min(ph, 1.f - ph) / (a.width * 0.5f);
        float fade = (float)std::min({1.0, age / 0.15, (a.dur - age) / 0.3});
        return d < 1.f ? (1.f - d) * fade : 0.f;
    }
    case AnimKind::Sparkle:
    {
        float k = 0;
        for(int s = 0; s < a.sparkle_n; ++s)
            if(a.sparkle_cells[s] == i)
                k = std::max(k, Env(age - a.dur * 0.5 * s / a.sparkle_n, 0.02, a.dur * 0.5));
        return k;
    }
    case AnimKind::Orbit:
    {
        const int spot = i % 9, h = i / 9;
        if(age > a.dur)
            return 0;
        float env = (float)std::min(1.0, (a.dur - age) / (a.dur * 0.25));
        float head = (float)age * a.rate;
        if(a.dz != 0) /* spiral: the comet climbs (or falls) through the heights */
        {
            float layer = 2.f - std::fmod(head * std::fabs(a.dz), 3.f); /* climb: layers per turn */
            if(a.dz < 0)
                layer = 2.f - layer;
            if(std::fabs((float)h - layer) > 0.75f)
                return 0;
        }
        else if(a.layer >= 0 && h != a.layer)
            return 0;
        if(kRingPos[spot] < 0)
            return 0.2f * env;
        float d = head - kRingPos[spot] / 8.f * a.dx;
        d -= std::floor(d);
        float k = d < a.tail ? (1.f - d / a.tail) : 0.f;
        return k * k * env;
    }
    case AnimKind::Strobe:
    {
        if(age > a.dur)
            return 0;
        double ph = age * a.rate;
        return (ph - std::floor(ph)) < 0.35 ? 1.f : 0.f;
    }
    case AnimKind::Spin:
    {
        if(age > a.dur)
            return 0;
        const int spot = i % 9, h = i / 9;
        if(a.layer >= 0 && h != a.layer)
            return 0;
        /* rotation angle: constant speed, or easing up / down like a real pinwheel */
        float x = (float)(age / a.dur);
        float rot;
        if(a.ease == 1)
            rot = x * x;
        else if(a.ease == 2)
            rot = 1.f - (1.f - x) * (1.f - x);
        else if(a.ease == 3)
            rot = x * x * (3.f - 2.f * x);
        else
            rot = x;
        rot *= a.turns * a.dx;
        float env = (float)std::min({1.0, age / 0.2, (a.dur - age) / 0.4});
        if(kRingPos[spot] < 0) /* hub: soft mix of all blades */
        {
            Rgb m;
            for(int k = 0; k < a.ncols; ++k)
                m = Add(m, Scale(a.cols[k], 1.f / a.ncols));
            *col = m;
            return 0.5f * env;
        }
        *col = ListColour(a, kRingPos[spot] / 8.f - rot);
        return env;
    }
    case AnimKind::Cycle:
    {
        if(age > a.dur)
            return 0;
        float env = (float)std::min({1.0, age / std::max(a.attack, 0.01), (a.dur - age) / 0.3});
        *col = ListColour(a, (float)(age / a.dur) * a.turns * (float)a.ncols / (float)a.ncols);
        return env;
    }
    }
    return 0;
}

void Render(Engine* eng, Light** lights, Fan** fans, int nfans, Rumble* rumble)
{
    Rgb last[kCells];
    for(auto& c : last)
        c = {-1, -1, -1};
    float last_fan = -1;
    std::string last_wave;
    float last_ri = -1;
    double next_reload = 0, next_focus = 0;
    double last_t = Now();
    bool active = false;
    float master = 0; /* everything fades in / out with the game being in front */

    while(!g_quit)
    {
        Rgb out[kCells];
        float fan = 0;
        std::string wave;
        float ri = 0, rs = 1;
        const double now = Now();
        const double dt = now - last_t;
        last_t = now;
        if(now >= next_focus)
        {
            next_focus = now + 0.25;
            const bool a = g_connected && GameInFront();
            if(a != active)
            {
                std::lock_guard<std::mutex> lock(g_mx);
                StopFeel();
                std::printf(a ? "game in front: on\n" : "game not in front: dark\n");
            }
            active = a;
        }
        master += ((active ? 1.f : 0.f) - master) * (float)std::min(1.0, dt / (active ? 0.3 : 0.25));
        {
            std::lock_guard<std::mutex> lock(g_mx);
            const double t = Now();
            if(t >= next_reload)
            {
                LoadFx(true);
                next_reload = t + 0.5;
            }
            for(size_t k = 0; k < g_pending.size();)
            {
                if(g_pending[k].when <= t)
                {
                    Pending pd = g_pending[k];
                    g_pending.erase(g_pending.begin() + k);
                    g_phase_len = pd.phase_len;
                    RunStepNow(pd.step, pd.ev, pd.v, pd.rolling);
                    g_phase_len = 1.f;
                }
                else
                    ++k;
            }
            Background(t, out);

            /* effects: each cell shows the strongest effect's colour (weighted by k^2, so
               overlapping effects don't wash out to white) and covers the bed by that much */
            Rgb wsum[kCells];
            float wk[kCells]{}, cover[kCells]{};
            auto put = [&](int i, Rgb col, float k) {
                wsum[i] = Add(wsum[i], Scale(col, k * k));
                wk[i] += k * k;
                cover[i] = std::max(cover[i], k);
            };
            for(auto it = g_anims.begin(); it != g_anims.end();)
            {
                const Anim& a = *it;
                const double age = t - a.t0;
                float kill = 1.f;
                if(a.kill_t >= 0)
                    kill = 1.f - (float)((t - a.kill_t) / 0.35);
                if(age > a.dur + 2.0 || kill <= 0.f)
                {
                    it = g_anims.erase(it);
                    continue;
                }
                for(int i = 0; i < kCells; ++i)
                {
                    Rgb col = a.col;
                    if(a.two_colour)
                        col = Mix(a.col, a.col2, Clamp01((float)(age / a.dur)));
                    float k = AnimAt(a, i, age, &col) * a.level * kill;
                    if(k > 0)
                        put(i, col, std::min(k, 1.f));
                }
                ++it;
            }
            /* the spinner: integrate its angle, ease speed and brightness */
            {
                Spinner& sp = g_spinner;
                const bool on = t < sp.until;
                const float fdt = (float)dt;
                sp.rate += ((on ? sp.target : 0.f) - sp.rate) * std::min(1.f, fdt / sp.inertia);
                sp.angle += sp.rate * sp.dir * fdt;
                const float lv_target = on ? sp.max_level : 0.f;
                sp.level += (lv_target - sp.level) * std::min(1.f, fdt / (on ? 0.2f : 0.4f));
                if(sp.level > 0.01f && sp.ncols > 0)
                {
                    Anim a; /* reuse the list colour helper */
                    std::copy(sp.cols, sp.cols + sp.ncols, a.cols);
                    a.ncols = sp.ncols;
                    a.blend = sp.blend;
                    Rgb hub;
                    for(int k = 0; k < sp.ncols; ++k)
                        hub = Add(hub, Scale(sp.cols[k], 1.f / sp.ncols));
                    for(int i = 0; i < kCells; ++i)
                    {
                        if(sp.layer >= 0 && i / 9 != sp.layer)
                            continue;
                        const int rp = kRingPos[i % 9];
                        put(i, rp < 0 ? hub : ListColour(a, rp / 8.f - (float)sp.angle), (rp < 0 ? 0.5f : 1.f) * sp.level);
                    }
                }
            }
            for(int i = 0; i < kCells; ++i)
            {
                if(cover[i] > 0)
                {
                    const float c = std::min(cover[i], 1.f);
                    out[i] = Clamp(Add(Scale(out[i], 1.f - c), Scale(wsum[i], c / wk[i])));
                }
                out[i] = Scale(out[i], master);
            }

            /* fan: gusts, drag hold, curves; tired after long use */
            fan = t < g_fan_hold_until ? g_fan_hold : (g_fan_hold = 0);
            for(auto it = g_gusts.begin(); it != g_gusts.end();)
            {
                if(it->Done(t))
                {
                    it = g_gusts.erase(it);
                    continue;
                }
                fan = std::max(fan, it->At(t));
                ++it;
            }
            for(auto it = g_fan_curves.begin(); it != g_fan_curves.end();)
            {
                if(it->Done(t))
                {
                    it = g_fan_curves.erase(it);
                    continue;
                }
                fan = std::max(fan, it->At(t));
                ++it;
            }
            if(t < g_rumble_until)
            {
                wave = g_rumble_wave;
                ri = g_rumble_int;
                rs = g_rumble_speed;
            }
            else
                g_rumble_int = 0;
            for(auto it = g_rumble_curves.begin(); it != g_rumble_curves.end();)
            {
                if(it->Done(t))
                {
                    it = g_rumble_curves.erase(it);
                    continue;
                }
                float c = it->At(t);
                if(c > ri)
                {
                    ri = c;
                    wave = it->wave;
                    rs = it->speed;
                }
                ++it;
            }
            const float fdt = (float)dt;
            g_fan_duty = std::clamp(g_fan_duty + (fan > 0.05f ? fdt : -0.6f * fdt), 0.f, 8.f);
            g_rumble_duty = std::clamp(g_rumble_duty + (ri > 0.05f ? fdt : -0.6f * fdt), 0.f, 6.f);
            fan *= g_fan_duty > 4.f ? 1.f - 0.5f * (g_fan_duty - 4.f) / 4.f : 1.f;
            ri *= g_rumble_duty > 2.f ? 1.f - 0.6f * (g_rumble_duty - 2.f) / 4.f : 1.f;
            ri = std::min(ri, 0.85f);
            if(!active)
                fan = ri = 0;
        }

        for(int i = 0; i < kCells; ++i)
        {
            if(!lights[i])
                continue;
            Rgb c = out[i];
            if(std::fabs(c.r - last[i].r) + std::fabs(c.g - last[i].g) + std::fabs(c.b - last[i].b) > 0.01f)
            {
                lights[i]->setCol(lights[i], c.r, c.g, c.b);
                last[i] = c;
            }
        }
        fan = std::round(fan * 20.f) / 20.f;
        if(fan != last_fan)
        {
            for(int i = 0; i < nfans; ++i)
                if(fans[i])
                    fans[i]->setIntensity(fans[i], fan);
            last_fan = fan;
        }
        ri = std::round(ri * 50.f) / 50.f;
        if(rumble && (wave != last_wave || std::fabs(ri - last_ri) > 0.019f))
        {
            rumble->setRumble(rumble, wave.empty() ? "amBX_thud" : wave.c_str(), rs, ri);
            last_wave = wave;
            last_ri = ri;
        }

        eng->update(eng, 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    /* clean end: everything dark and still */
    for(int i = 0; i < kCells; ++i)
        if(lights[i])
        {
            lights[i]->setFadeTime(lights[i], 0);
            lights[i]->setCol(lights[i], 0, 0, 0);
        }
    for(int i = 0; i < nfans; ++i)
        if(fans[i])
            fans[i]->setIntensity(fans[i], 0);
    if(rumble)
        rumble->setRumble(rumble, "amBX_thud", 1, 0);
    eng->update(eng, 0);
}

std::string ExeDir()
{
    char p[MAX_PATH]{};
    GetModuleFileNameA(nullptr, p, MAX_PATH);
    std::string s = p;
    return s.substr(0, s.find_last_of("\\/"));
}

HMODULE LoadAmbxRuntime(const char* override_path)
{
    if(override_path)
        return LoadLibraryA(override_path);
    /* The installed amBX runtime (from the user's amBX install). */
    const char* candidates[] = {
        "C:\\Program Files (x86)\\amBX\\amBX SDK (February 2009)\\amBX_API\\Lib\\ambxrt.dll",
        "C:\\Program Files (x86)\\amBX\\amBX SDK (February 2009)\\Examples\\bin\\ambxrt.dll",
        "ambxrt.dll",
    };
    for(const char* c : candidates)
        if(HMODULE h = LoadLibraryA(c))
        {
            std::printf("runtime: %s\n", c);
            return h;
        }
    return nullptr;
}

} // namespace

int main(int argc, char** argv)
{
    const char* runtime = nullptr;
    std::string game = "D:\\Steam\\steamapps\\common\\Metamorphabet";
    int port = 37771;
    for(int i = 1; i < argc; ++i)
    {
        if(!std::strcmp(argv[i], "--runtime") && i + 1 < argc)
            runtime = argv[++i];
        else if(!std::strcmp(argv[i], "--game") && i + 1 < argc)
            game = argv[++i];
        else if(!std::strcmp(argv[i], "--log") && i + 1 < argc)
            g_log = std::fopen(argv[++i], "a");
        else if(!std::strcmp(argv[i], "--fx") && i + 1 < argc)
            g_fx_path = argv[++i];
        else if(!std::strcmp(argv[i], "--port") && i + 1 < argc)
            port = std::atoi(argv[++i]);
        else
        {
            std::printf("usage: meta_bridge [--game <Metamorphabet folder>] [--runtime <ambxrt.dll>] [--fx <file.fx>] [--log <events.log>] [--port n]\n");
            return 1;
        }
    }
    setvbuf(stdout, nullptr, _IONBF, 0);
        SetConsoleCtrlHandler(OnCtrl, TRUE);

    LoadPalettes(game + "\\_assets\\xml\\palettes.xml");
    if(g_fx_path.empty())
        g_fx_path = ExeDir() + "\\metamorphabet.fx";
    LoadFx(false);
    if(g_palettes.count("Title"))
        g_pal = g_palettes["Title"];

    HMODULE rt = LoadAmbxRuntime(runtime);
    if(!rt)
    {
        std::printf("amBX runtime (ambxrt.dll) not found; pass --runtime\n");
        return 2;
    }
    auto create = (FnCreate)GetProcAddress(rt, "amBXCreateInterface");
    Engine* eng = nullptr;
    if(!create || create(&eng, 1, 0, "Metamorphabet amBX bridge", "1.0", nullptr, 0) != amBX_OK || !eng)
    {
        std::printf("amBXCreateInterface failed (is the amBX service running?)\n");
        return 3;
    }

    /* 27 lights: every compass spot at each height (top, middle, bottom) */
    Light* lights[kCells]{};
    for(int i = 0; i < kCells; ++i)
        if(eng->createLight(eng, kLightLoc[i % 9], kHeightBit[i / 9], &lights[i]) == amBX_OK && lights[i])
            lights[i]->setFadeTime(lights[i], 40);
    Fan* fans[2]{};
    /* whole sides, so real amBX fans placed front-left/right (NW/NE) are covered too */
    eng->createFan(eng, NW | W | SW, kEvery, &fans[0]);
    eng->createFan(eng, NE | E | SE, kEvery, &fans[1]);
    Rumble* rumble = nullptr;
    eng->createRumble(eng, N | NE | E | SE | S | SW | W | NW | C, kEvery, &rumble);
    std::printf("amBX ready: lights=%d fans=%d rumble=%d\n",
                (int)std::count_if(lights, lights + kCells, [](Light* l) { return l != nullptr; }),
                (fans[0] ? 1 : 0) + (fans[1] ? 1 : 0), rumble ? 1 : 0);

    std::thread render(Render, eng, lights, fans, 2, rumble);

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    BOOL yes = TRUE;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
    if(bind(srv, (sockaddr*)&addr, sizeof(addr)) != 0 || listen(srv, 1) != 0)
    {
        std::printf("cannot listen on 127.0.0.1:%d\n", port);
        g_quit = true;
    }
    else
        std::printf("listening on 127.0.0.1:%d\n", port);

    while(!g_quit)
    {
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(srv, &rd);
        timeval tv{0, 200000};
        if(select(0, &rd, nullptr, nullptr, &tv) <= 0)
            continue;
        SOCKET c = accept(srv, nullptr, nullptr);
        if(c == INVALID_SOCKET)
            continue;
        std::printf("game connected\n");
        g_connected = true;
        std::string buf;
        char tmp[4096];
        while(!g_quit)
        {
            FD_ZERO(&rd);
            FD_SET(c, &rd);
            if(select(0, &rd, nullptr, nullptr, &tv) <= 0)
                continue;
            int n = recv(c, tmp, sizeof(tmp), 0);
            if(n <= 0)
                break;
            buf.append(tmp, n);
            size_t nl;
            while((nl = buf.find('\n')) != std::string::npos)
            {
                OnLine(buf.substr(0, nl));
                buf.erase(0, nl + 1);
            }
        }
        closesocket(c);
        g_connected = false;
        {
            std::lock_guard<std::mutex> lock(g_mx);
            g_set.clear(); /* the next start begins cleanly from the title */
            NewScene(true);
        }
        std::printf("game disconnected\n");
    }

    g_quit = true;
    render.join();
    for(Light* l : lights)
        if(l)
            l->release(l);
    for(Fan* f : fans)
        if(f)
            f->release(f);
    if(rumble)
        rumble->release(rumble);
    eng->release(eng);
    closesocket(srv);
    WSACleanup();
    return 0;
}
