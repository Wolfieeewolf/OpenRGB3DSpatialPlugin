// SPDX-License-Identifier: GPL-2.0-only
// Metamorphabet amBX bridge: listens for events from the game mod (127.0.0.1:37771)
// and drives lights, fans and rumble through the installed Philips amBX runtime
// (ambxrt.dll, loaded at run time from the user's own amBX install).
//
// Wire format from the mod, one line each:
//   S <set>            letter / scene set became active ("A".."Z", "Title", "Menu", "nav")
//   E <event> <value>  one-shot sound event, value 0..1
//   R <event> <value>  rolling (sustained) sound, resent every >=100 ms while it lasts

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
   Pattern: * matches any text; the first matching block wins.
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
    std::string pattern;
    std::vector<Step> steps;
};

std::vector<Rule> g_rules;
std::string g_fx_path;
FILETIME g_fx_time{};

bool Glob(const char* p, const char* s)
{
    if(*p == 0)
        return *s == 0;
    if(*p == '*')
        return Glob(p + 1, s) || (*s && Glob(p, s + 1));
    return *s && (*p == *s) && Glob(p + 1, s + 1);
}

void LoadFx(bool quiet)
{
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if(!GetFileAttributesExA(g_fx_path.c_str(), GetFileExInfoStandard, &fa))
    {
        if(!quiet)
            std::printf("fx: %s not found\n", g_fx_path.c_str());
        return;
    }
    if(CompareFileTime(&fa.ftLastWriteTime, &g_fx_time) == 0)
        return;
    g_fx_time = fa.ftLastWriteTime;
    FILE* f = std::fopen(g_fx_path.c_str(), "rb");
    if(!f)
        return;
    std::vector<Rule> rules;
    char line[1024];
    while(std::fgets(line, sizeof(line), f))
    {
        std::string s = line;
        size_t hash = s.find('#');
        if(hash != std::string::npos && !(hash > 0 && s[hash - 1] == '='))
            s = s.substr(0, hash);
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
        if((tok[0] == "on" || tok[0] == "roll") && tok.size() >= 2)
        {
            Rule r;
            r.rolling = tok[0] == "roll";
            r.pattern = tok[1];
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
    g_rules.swap(rules);
    std::printf("fx: loaded %zu rules from %s\n", g_rules.size(), g_fx_path.c_str());
}

/* ---- Effect state ----------------------------------------------------------------- */

using Clock = std::chrono::steady_clock;
double Now()
{
    static const auto t0 = Clock::now();
    return std::chrono::duration<double>(Clock::now() - t0).count();
}

/* Cell positions on the 3x3 plan: x -1..1 (left..right), y -1..1 (top..bottom). */
constexpr float kCellX[9] = {-1, 0, 1, -1, 0, 1, -1, 0, 1};
constexpr float kCellY[9] = {-1, -1, -1, 0, 0, 0, 1, 1, 1};

enum class AnimKind
{
    Flash,
    Ripple,
    Sweep,
    Sparkle,
    Orbit
};

struct Anim
{
    AnimKind kind = AnimKind::Flash;
    Rgb col;
    unsigned mask = 0x1FF; /* cells */
    double t0 = 0, dur = 0.4, attack = 0.03;
    float level = 1;
    float ox = 0, oy = 0, speed = 3, width = 0.6f; /* ripple */
    float dx = 1, dy = 0;                          /* sweep direction; (0,0)=out */
    bool inward = false;
    float turns = 1;   /* orbit: laps over dur */
    float tail = 0.35f; /* orbit: tail length in laps */
    int sparkle_cells[9]{};
    int sparkle_n = 0;
};

std::mutex g_mx;
Palette g_pal;
std::string g_set;
std::vector<Anim> g_anims;
float g_fan_hold = 0;
double g_fan_hold_until = 0;
float g_gust = 0;
double g_gust_until = 0;
std::string g_rumble_wave;
float g_rumble_int = 0, g_rumble_speed = 1;
double g_rumble_until = 0;
Rgb g_tint;
float g_tint_level = 0;
double g_tint_until = 0;
struct Scene
{
    bool on = false;
    Rgb row[3];
    float level = 0.6f;
    float drift = 1;
    double t0 = 0, fade = 1;
    Rgb prev[3]; /* rows being faded out */
};
Scene g_scene;

struct Pending
{
    double when;
    Step step;
    std::string ev;
    float v;
    bool rolling;
};
std::vector<Pending> g_pending;

int g_accent_ix = 0;
int g_step_ix = 0;
unsigned g_rand = 12345;
std::map<std::string, double> g_roll_seen; /* rolling event → last time seen */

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

/* First word of the event that names a palette colour of the current set, if any. */
bool SelfColour(const std::string& ev, Rgb* out)
{
    /* whole event name first ("sky.dawn"), then each word */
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
        const std::string& s = pass == 0 ? spec : fallback;
        if(s == "white")
            return {1, 1, 1};
        if(s == "accent")
            return Vivid(NextAccent(), 1.3f, 1.f);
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

unsigned ResolveCells(const std::string& spec)
{
    if(spec.empty() || spec == "all")
        return 0x1FF;
    static const std::map<std::string, unsigned> names = {
        {"nw", 1u << 0}, {"n", 1u << 1}, {"ne", 1u << 2}, {"w", 1u << 3}, {"c", 1u << 4},
        {"centre", 1u << 4}, {"center", 1u << 4}, {"e", 1u << 5}, {"sw", 1u << 6}, {"s", 1u << 7},
        {"se", 1u << 8}, {"top", 0x7}, {"mid", 0x38}, {"bottom", 0x1C0}, {"left", 0x49},
        {"right", 0x124}, {"ring", 0x1EF}};
    unsigned m = 0;
    size_t p = 0;
    while(p <= spec.size())
    {
        size_t q = spec.find(',', p);
        std::string w = spec.substr(p, q == std::string::npos ? std::string::npos : q - p);
        if(w == "rand")
            m |= 1u << (Rand() % 9);
        else if(w == "step")
            m |= (g_step_ix++ % 2) ? (1u << 6) : (1u << 8);
        else
        {
            auto it = names.find(w);
            if(it != names.end())
                m |= it->second;
        }
        if(q == std::string::npos)
            break;
        p = q + 1;
    }
    return m ? m : 0x1FF;
}

void CellCentre(const std::string& spec, float* x, float* y)
{
    unsigned m = ResolveCells(spec.empty() ? "c" : spec);
    float sx = 0, sy = 0;
    int n = 0;
    for(int i = 0; i < 9; ++i)
        if(m & (1u << i))
        {
            sx += kCellX[i];
            sy += kCellY[i];
            ++n;
        }
    *x = n ? sx / n : 0;
    *y = n ? sy / n : 0;
}

void PushAnim(const Anim& a)
{
    g_anims.push_back(a);
    if(g_anims.size() > 48)
        g_anims.erase(g_anims.begin());
}

void RunStepNow(const Step& st, const std::string& ev, float v, bool rolling);

/* at= delays a step, repeat=/every= repeats it (strobes, heartbeats, footsteps). */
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
            RunStepNow(st, ev, v, rolling);
        else
            g_pending.push_back({when, st, ev, v, rolling});
    }
    if(g_pending.size() > 256)
        g_pending.erase(g_pending.begin(), g_pending.begin() + (g_pending.size() - 256));
}

void RunStepNow(const Step& st, const std::string& ev, float v, bool rolling)
{
    const double t = Now();
    if(st.kind == "fan")
    {
        float lvl = Clamp01(st.N("level", 0.5f).Eval(v));
        double dur = st.N("dur", rolling ? 0.35f : 0.6f).Eval(v);
        if(rolling)
        {
            g_fan_hold = std::max(g_fan_hold, lvl);
            g_fan_hold_until = std::max(g_fan_hold_until, t + dur);
        }
        else
        {
            g_gust = std::max(g_gust, lvl);
            g_gust_until = std::max(g_gust_until, t + dur);
        }
        return;
    }
    if(st.kind == "rumble")
    {
        float lvl = Clamp01(st.N("level", 0.5f).Eval(v));
        if(lvl >= g_rumble_int || t > g_rumble_until)
        {
            g_rumble_wave = st.Get("wave", "amBX_thud");
            g_rumble_int = lvl;
            g_rumble_speed = std::clamp(st.N("speed", 1.f).Eval(v), 0.1f, 10.f);
        }
        g_rumble_until = std::max(g_rumble_until, t + st.N("dur", 0.3f).Eval(v));
        return;
    }
    if(st.kind == "ambient")
    {
        g_tint = ResolveColour(st.Get("colour", st.Get("color").c_str()), ev);
        g_tint_level = Clamp01(st.N("level", 0.6f).Eval(v));
        g_tint_until = t + st.N("hold", rolling ? 0.6f : 2.f).Eval(v);
        return;
    }

    if(st.kind == "scene")
    {
        /* persistent mood layer: top / mid / bottom rows; "off" returns to the letter palette */
        for(int r = 0; r < 3; ++r)
            g_scene.prev[r] = g_scene.on ? g_scene.row[r] : Rgb{};
        if(st.Get("colour", st.Get("color").c_str()) == "off")
        {
            g_scene.on = false;
            return;
        }
        const char* keys[3] = {"top", "mid", "bottom"};
        std::string all = st.Get("colour", st.Get("color").c_str());
        for(int r = 0; r < 3; ++r)
        {
            std::string spec = st.Get(keys[r], all.c_str());
            g_scene.row[r] = ResolveColour(spec.empty() ? "self" : spec, ev);
        }
        g_scene.level = Clamp01(st.N("level", 0.6f).Eval(v));
        g_scene.drift = st.N("drift", 1.f).Eval(v);
        g_scene.fade = std::max(0.05f, st.N("fade", 1.f).Eval(v));
        g_scene.t0 = t;
        g_scene.on = true;
        return;
    }

    Anim a;
    a.t0 = t;
    a.col = ResolveColour(st.Get("colour", st.Get("color").c_str()), ev);
    a.level = Clamp01(st.N("level", 1.f).Eval(v));
    a.dur = std::max(0.05f, st.N("dur", 0.5f).Eval(v));
    a.attack = std::max(0.f, st.N("attack", 0.03f).Eval(v));
    if(st.kind == "flash")
    {
        a.kind = AnimKind::Flash;
        a.mask = ResolveCells(st.Get("cells"));
    }
    else if(st.kind == "ripple")
    {
        a.kind = AnimKind::Ripple;
        CellCentre(st.Get("from"), &a.ox, &a.oy);
        a.speed = st.N("speed", 4.f).Eval(v);
        a.width = st.N("width", 0.7f).Eval(v);
    }
    else if(st.kind == "sweep")
    {
        a.kind = AnimKind::Sweep;
        std::string d = st.Get("dir", "lr");
        a.dx = d == "lr" ? 1.f : d == "rl" ? -1.f : 0.f;
        a.dy = d == "down" ? 1.f : d == "up" ? -1.f : 0.f;
        a.inward = d == "in";
        a.width = st.N("width", 0.8f).Eval(v);
    }
    else if(st.kind == "orbit")
    {
        a.kind = AnimKind::Orbit;
        a.turns = st.N("turns", 1.f).Eval(v);
        a.tail = std::clamp(st.N("tail", 0.35f).Eval(v), 0.05f, 1.f);
        a.dx = st.Get("dir", "cw") == "ccw" ? -1.f : 1.f;
    }
    else if(st.kind == "sparkle")
    {
        a.kind = AnimKind::Sparkle;
        a.sparkle_n = std::clamp((int)st.N("count", 4.f).Eval(v), 1, 9);
        for(int k = 0; k < a.sparkle_n; ++k)
            a.sparkle_cells[k] = Rand() % 9;
    }
    else
        return;
    PushAnim(a);
}

void Fire(const std::string& ev, float v, bool rolling)
{
    for(const Rule& r : g_rules)
    {
        if(r.rolling != rolling || !Glob(r.pattern.c_str(), ev.c_str()))
            continue;
        for(const Step& st : r.steps)
            RunStep(st, ev, v, rolling);
        return;
    }
}

FILE* g_log = nullptr;

void OnLine(const std::string& line)
{
    if(line.size() < 3)
        return;
    if(g_log)
    {
        std::fprintf(g_log, "%.3f %s\n", Now(), line.c_str());
        std::fflush(g_log);
    }
    std::lock_guard<std::mutex> lock(g_mx);
    const char kind = line[0];
    std::string rest = line.substr(2);
    if(kind == 'S')
    {
        auto it = g_palettes.find(rest);
        if(it != g_palettes.end() && (rest.size() == 1 || rest == "Title" || rest == "Menu"))
        {
            g_pal = it->second;
            g_set = rest;
            g_accent_ix = 0;
            g_scene.on = false;
            g_pending.clear();
            std::printf("set %s (%zu accents)\n", rest.c_str(), g_pal.accents.size());
            Fire("set." + rest, 1.f, false);
        }
        return;
    }
    size_t sp = rest.rfind(' ');
    if(kind == 'P')
    {
        /* phase start: "P <name> <frames>" (60 fps). Fires "phase.<set>.<name>". */
        std::string name = sp == std::string::npos ? rest : rest.substr(0, sp);
        float frames = sp == std::string::npos ? 0.f : (float)std::atof(rest.c_str() + sp + 1);
        g_phase_len = (frames > 0 && std::isfinite(frames)) ? frames / 60.f : 1.f;
        Fire("phase." + g_set + "." + name, 1.f, false);
        g_phase_len = 1.f;
        return;
    }
    std::string ev = sp == std::string::npos ? rest : rest.substr(0, sp);
    float v = sp == std::string::npos ? 1.f : (float)std::atof(rest.c_str() + sp + 1);
    v = Clamp01(v);
    if(kind == 'E')
        Fire(ev, v > 0 ? v : 1.f, false);
    else if(kind == 'R')
    {
        /* rolling start → also fire "<event>.start" one-shots */
        double t = Now();
        auto it = g_roll_seen.find(ev);
        if(it == g_roll_seen.end() || t - it->second > 0.5)
            Fire(ev + ".start", v, false);
        g_roll_seen[ev] = t;
        Fire(ev, v, true);
    }
}

/* ---- Output loop ---------------------------------------------------------------- */

std::atomic<bool> g_quit{false};

BOOL WINAPI OnCtrl(DWORD)
{
    g_quit = true;
    return TRUE;
}

/* Envelope: quick attack, smooth (squared) release. */
float Env(double age, double attack, double dur)
{
    if(age < 0 || age > dur)
        return 0;
    if(age < attack)
        return (float)(age / std::max(attack, 1e-3));
    float k = (float)(1.0 - (age - attack) / std::max(dur - attack, 1e-3));
    return k * k;
}

/* Ambient: three palette colours by row with a slow drift. */
/* ---- Screen colours: the game window, split into 3x3 zones ---------------------- */

bool g_use_screen = true;
bool g_screen_ok = false;
Rgb g_screen[9];       /* smoothed zone colours */
float g_screen_gain = 1.25f;
float g_screen_sat = 1.25f;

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
            /* only top-level windows of Metamorphabet.exe itself */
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

/* Grab the window's client area (as shown on screen), shrink it and average each zone.
   Bright, colourful pixels count more so the scene's real colours win over dark gaps. */
void CaptureScreen(double dt)
{
    HWND h = FindGameWindow();
    if(!h || IsIconic(h))
    {
        g_screen_ok = false;
        return;
    }
    RECT rc;
    GetClientRect(h, &rc);
    POINT o{0, 0};
    ClientToScreen(h, &o);
    const int w = rc.right - rc.left, hgt = rc.bottom - rc.top;
    if(w < 16 || hgt < 16)
        return;
    constexpr int CW = 48, CH = 36;
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = CW;
    bi.bmiHeader.biHeight = -CH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    SetStretchBltMode(mem, HALFTONE);
    StretchBlt(mem, 0, 0, CW, CH, screen, o.x, o.y, w, hgt, SRCCOPY);
    GdiFlush();
    const std::uint8_t* px = (const std::uint8_t*)bits;
    Rgb sum[9];
    float wsum[9]{};
    for(int y = 0; y < CH; ++y)
        for(int x = 0; x < CW; ++x)
        {
            const std::uint8_t* q = px + (y * CW + x) * 4;
            Rgb c{q[2] / 255.f, q[1] / 255.f, q[0] / 255.f};
            float mx = std::max({c.r, c.g, c.b}), mn = std::min({c.r, c.g, c.b});
            float sat = mx > 0 ? (mx - mn) / mx : 0;
            float wgt = 0.15f + mx * (0.5f + sat);
            int zi = (y * 3 / CH) * 3 + (x * 3 / CW);
            sum[zi] = Add(sum[zi], Scale(c, wgt));
            wsum[zi] += wgt;
        }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);

    const float k = (float)std::min(1.0, dt / 0.12); /* ~120 ms smoothing */
    for(int i = 0; i < 9; ++i)
    {
        Rgb c = wsum[i] > 0 ? Scale(sum[i], 1.f / wsum[i]) : Rgb{};
        float l = Luma(c);
        c = Clamp({l + (c.r - l) * g_screen_sat, l + (c.g - l) * g_screen_sat, l + (c.b - l) * g_screen_sat});
        c = Clamp(Scale(c, g_screen_gain));
        g_screen[i] = g_screen_ok ? Mix(g_screen[i], c, k) : c;
    }
    g_screen_ok = true;
}

void Ambient(double t, Rgb* out)
{
    if(g_use_screen && g_screen_ok)
    {
        for(int i = 0; i < 9; ++i)
            out[i] = g_screen[i];
        if(t < g_tint_until)
        {
            float k = g_tint_level * (float)std::min(1.0, (g_tint_until - t) / 0.4);
            for(int i = 0; i < 9; ++i)
                out[i] = Mix(out[i], Scale(g_tint, 0.8f), k);
        }
        return;
    }
    const Palette& p = g_pal;
    Rgb top, mid, bot;
    auto pick = [&](const char* name, Rgb def) {
        auto it = p.named.find(name);
        return it != p.named.end() ? it->second : def;
    };
    Rgb a0 = p.accents.empty() ? Rgb{0.4f, 0.3f, 0.6f} : p.accents[0];
    Rgb a1 = p.accents.size() > 1 ? p.accents[1] : a0;
    Rgb face = pick("face", a0);
    top = Mix(Vivid(face, 1.4f, 0.55f), Vivid(a1, 1.3f, 0.45f), 0.35f);
    mid = Vivid(Mix(p.bg, face, 0.6f), 1.4f, 0.4f);
    bot = Vivid(p.bg.r + p.bg.g + p.bg.b > 0.02f ? p.bg : face, 1.4f, 0.28f);

    for(int i = 0; i < 9; ++i)
    {
        const int row = i / 3;
        Rgb base = row == 0 ? top : row == 1 ? mid : bot;
        /* slow drift: brightness wave moving left→right, plus gentle breathing */
        float wave = 0.85f + 0.15f * (float)std::sin(t * 0.9 - kCellX[i] * 1.2 + row * 0.7);
        float breathe = 0.92f + 0.08f * (float)std::sin(t * 0.35);
        out[i] = Scale(base, wave * breathe);
    }
    if(g_scene.on || (t - g_scene.t0) < g_scene.fade)
    {
        float in = (float)std::min(1.0, (t - g_scene.t0) / g_scene.fade);
        for(int i = 0; i < 9; ++i)
        {
            const int row = i / 3;
            float wave = 1.f + 0.18f * g_scene.drift *
                                   (float)std::sin(t * 0.7 + kCellX[i] * 1.5 - row * 0.9);
            Rgb target = g_scene.on ? Scale(g_scene.row[row], g_scene.level * wave) : out[i];
            Rgb from = Mix(out[i], Scale(g_scene.prev[row], g_scene.level), g_scene.prev[row].r +
                           g_scene.prev[row].g + g_scene.prev[row].b > 0 ? 1.f : 0.f);
            out[i] = Clamp(Mix(from, target, in));
        }
    }
    if(t < g_tint_until)
    {
        float k = g_tint_level * (float)std::min(1.0, (g_tint_until - t) / 0.4);
        for(int i = 0; i < 9; ++i)
            out[i] = Mix(out[i], Scale(g_tint, 0.8f), k);
    }
}

void Render(Engine* eng, Light** lights, Fan** fans, int nfans, Rumble* rumble)
{
    Rgb last[9];
    for(auto& c : last)
        c = {-1, -1, -1};
    float last_fan = -1;
    std::string last_wave;
    float last_ri = -1;
    double next_reload = 0;
    double last_cap = Now();

    while(!g_quit)
    {
        Rgb out[9];
        float fan = 0;
        std::string wave;
        float ri = 0, rs = 1;
        if(g_use_screen)
        {
            double tc = Now();
            CaptureScreen(tc - last_cap);
            last_cap = tc;
        }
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
                    RunStepNow(pd.step, pd.ev, pd.v, pd.rolling);
                }
                else
                    ++k;
            }
            Ambient(t, out);

            /* additive light layer from animations, then blended over ambient */
            Rgb add[9];
            float cover[9]{};
            for(auto it = g_anims.begin(); it != g_anims.end();)
            {
                const Anim& a = *it;
                double age = t - a.t0;
                if(age > a.dur + 1.5)
                {
                    it = g_anims.erase(it);
                    continue;
                }
                for(int i = 0; i < 9; ++i)
                {
                    float k = 0;
                    switch(a.kind)
                    {
                    case AnimKind::Flash:
                        if(a.mask & (1u << i))
                            k = Env(age, a.attack, a.dur);
                        break;
                    case AnimKind::Ripple:
                    {
                        float d = std::hypot(kCellX[i] - a.ox, kCellY[i] - a.oy);
                        double delay = d / std::max(a.speed, 0.1f);
                        k = Env(age - delay, a.attack, a.dur);
                        k *= 1.f - 0.25f * d / 2.83f;
                        break;
                    }
                    case AnimKind::Sweep:
                    {
                        float pos;
                        if(a.dx == 0 && a.dy == 0)
                        {
                            float d = std::hypot(kCellX[i], kCellY[i]) / 1.42f;
                            pos = a.inward ? 1.f - d : d;
                        }
                        else
                            pos = (kCellX[i] * a.dx + kCellY[i] * a.dy + 1.f) * 0.5f;
                        double delay = pos * a.dur * 0.6;
                        k = Env(age - delay, a.attack, a.dur * 0.55);
                        break;
                    }
                    case AnimKind::Orbit:
                    {
                        /* head runs around the ring (NW N NE E SE S SW W); centre glows softly */
                        static const int ring_pos[9] = {0, 1, 2, 7, -1, 3, 6, 5, 4};
                        float env = Env(age, a.attack, a.dur) > 0 ? 1.f : 0.f;
                        if(age > a.dur * 0.8)
                            env = (float)std::max(0.0, (a.dur - age) / (a.dur * 0.2));
                        if(ring_pos[i] < 0)
                        {
                            k = 0.25f * env;
                            break;
                        }
                        float head = (float)(age / a.dur) * a.turns;
                        float pos = ring_pos[i] / 8.f;
                        float d = head - pos * a.dx;
                        d -= std::floor(d);
                        k = d < a.tail ? (1.f - d / a.tail) : 0.f;
                        k = k * k * env;
                        break;
                    }
                    case AnimKind::Sparkle:
                        for(int s = 0; s < a.sparkle_n; ++s)
                            if(a.sparkle_cells[s] == i)
                            {
                                double delay = a.dur * 0.5 * s / a.sparkle_n;
                                k = std::max(k, Env(age - delay, 0.02, a.dur * 0.5));
                            }
                        break;
                    }
                    k *= a.level;
                    if(k <= 0)
                        continue;
                    add[i] = Add(add[i], Scale(a.col, k));
                    cover[i] = std::max(cover[i], k);
                }
                ++it;
            }
            for(int i = 0; i < 9; ++i)
            {
                if(cover[i] <= 0)
                    continue;
                /* colour of the effects layer, brightness = strongest effect */
                Rgb fx = Clamp(add[i]);
                out[i] = Clamp(Add(Scale(out[i], 1.f - 0.7f * std::min(cover[i], 1.f)), fx));
            }

            fan = t < g_fan_hold_until ? g_fan_hold : (g_fan_hold = 0);
            if(t < g_gust_until)
                fan = std::max(fan, g_gust * (float)std::min(1.0, (g_gust_until - t) / 0.3 + 0.3));
            else
                g_gust = 0;
            if(t < g_rumble_until)
            {
                wave = g_rumble_wave;
                ri = g_rumble_int;
                rs = g_rumble_speed;
            }
            else
                g_rumble_int = 0;
        }

        for(int i = 0; i < 9; ++i)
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
        if(rumble && (wave != last_wave || std::fabs(ri - last_ri) > 0.02f))
        {
            rumble->setRumble(rumble, wave.empty() ? "amBX_thud" : wave.c_str(), rs, ri);
            last_wave = wave;
            last_ri = ri;
        }
        eng->update(eng, 0); /* non-threaded mode: push changes to the devices */
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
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
        else if(!std::strcmp(argv[i], "--no-screen"))
            g_use_screen = false;
        else if(!std::strcmp(argv[i], "--log") && i + 1 < argc)
            g_log = std::fopen(argv[++i], "a");
        else if(!std::strcmp(argv[i], "--fx") && i + 1 < argc)
            g_fx_path = argv[++i];
        else if(!std::strcmp(argv[i], "--port") && i + 1 < argc)
            port = std::atoi(argv[++i]);
        else
        {
            std::printf("usage: meta_bridge [--game <Metamorphabet folder>] [--runtime <ambxrt.dll>] [--fx <file.fx>] [--log <events.log>] [--no-screen] [--port n]\n");
            return 1;
        }
    }
    setvbuf(stdout, nullptr, _IONBF, 0);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); /* real pixels for capture */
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

    Light* lights[9]{};
    for(int i = 0; i < 9; ++i)
        if(eng->createLight(eng, kLightLoc[i], kEvery, &lights[i]) == amBX_OK && lights[i])
            lights[i]->setFadeTime(lights[i], 40);
    Fan* fans[2]{};
    eng->createFan(eng, W, kEvery, &fans[0]);
    eng->createFan(eng, E, kEvery, &fans[1]);
    Rumble* rumble = nullptr;
    eng->createRumble(eng, C, kEvery, &rumble);
    std::printf("amBX ready: lights=%d fans=%d rumble=%d\n",
                (int)std::count_if(lights, lights + 9, [](Light* l) { return l != nullptr; }),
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
