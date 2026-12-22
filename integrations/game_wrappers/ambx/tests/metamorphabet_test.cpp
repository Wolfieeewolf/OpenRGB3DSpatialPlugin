// SPDX-License-Identifier: GPL-2.0-or-later
// Plays the Metamorphabet mod without the game: every rule of every letter, the sides, the colours,
// and that nothing can make the lights flash.
//   metamorphabet_test <amBX folder of the mod>
#include "../mods/metamorphabet/shim/meta_engine.h"
#include "check.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{

constexpr double kFrame = 0.02;

double g_t = 0;
MetaEngine::Output g_out;

/* What the room did since Listen(). */
struct Heard
{
    float left_rumble = 0, right_rumble = 0, left_fan = 0, right_fan = 0;
    float light = 0; /* biggest change of any light from what it was */
    MetaEngine::Rgb first[MetaEngine::kCells];
    MetaEngine::Rgb sum; /* of all lights over the time */
};
Heard g_heard;

/* Counts the flashes of one light: pairs of opposite changes of a tenth or more. */
struct FlashCount
{
    float extreme = 0;
    bool rising = false;
    std::vector<double> turns;
};
FlashCount g_flash[MetaEngine::kCells];
int g_most_flashes = 0; /* in any second, of any light */

float Luminance(const MetaEngine::Rgb& c)
{
    return 0.3f * c.r + 0.59f * c.g + 0.11f * c.b;
}

void WatchFlashes()
{
    for(int i = 0; i < MetaEngine::kCells; ++i)
    {
        FlashCount& f = g_flash[i];
        const float l = Luminance(g_out.light[i]);
        const float away = f.rising ? f.extreme - l : l - f.extreme;
        if(away < 0)
            f.extreme = l;
        else if(away >= 0.1f)
        {
            f.rising = !f.rising;
            f.extreme = l;
            f.turns.push_back(g_t);
        }
        while(!f.turns.empty() && f.turns.front() <= g_t - 1.0)
            f.turns.erase(f.turns.begin());
        g_most_flashes = std::max(g_most_flashes, (int)f.turns.size() / 2);
    }
}

void Run(double seconds, bool active = true)
{
    const int frames = (int)std::lround(seconds / kFrame);
    for(int n = 0; n < frames; ++n)
    {
        g_t += kFrame;
        MetaEngine::Tick(g_t, active, g_out);
        WatchFlashes();
        for(int s = 0; s < MetaEngine::kSpots; ++s)
        {
            float& rumble = s % 3 == 0 ? g_heard.left_rumble : g_heard.right_rumble;
            float& fan = s % 3 == 0 ? g_heard.left_fan : g_heard.right_fan;
            if(s % 3 == 1)
                continue;
            rumble = std::max(rumble, g_out.rumble[s].level);
            fan = std::max(fan, g_out.fan[s]);
        }
        for(int i = 0; i < MetaEngine::kCells; ++i)
        {
            const MetaEngine::Rgb& c = g_out.light[i];
            const MetaEngine::Rgb& was = g_heard.first[i];
            g_heard.light = std::max({g_heard.light, std::fabs(c.r - was.r), std::fabs(c.g - was.g), std::fabs(c.b - was.b)});
            g_heard.sum = {g_heard.sum.r + c.r, g_heard.sum.g + c.g, g_heard.sum.b + c.b};
        }
    }
}

void Listen()
{
    g_heard = Heard();
    std::copy(g_out.light, g_out.light + MetaEngine::kCells, g_heard.first);
}

void Send(const std::string& line)
{
    MetaEngine::Line(line, g_t);
}

/* A line that the game sends about 25 times a second while something lasts. */
void Hold(const std::string& line, double seconds)
{
    for(double t = 0; t < seconds; t += 0.04)
    {
        Send(line);
        Run(0.04);
    }
}

void Letter(const std::string& name)
{
    MetaEngine::Reset(g_t);
    Run(4);
    Send("S " + name);
    Run(12); /* its intro is over and the feel is rested */
    Listen();
}

/* ---- The effect files -------------------------------------------------------------------- */

struct Rule
{
    std::string file, scene, pattern;
    bool rolling = false, feel = false;
    float vmin = 0, vmax = 1;
    std::vector<std::string> kinds;
};

std::vector<std::string> Split(const std::string& s, const std::string& seps)
{
    std::vector<std::string> v(1);
    for(const char c : s)
    {
        if(seps.find(c) == std::string::npos)
            v.back() += c;
        else
            v.push_back(std::string());
    }
    return v;
}

const std::set<std::string> kFeelKeys = {"level", "dur", "attack", "release", "pan", "wave", "speed", "at", "repeat", "every"};
const std::set<std::string> kLightKeys = {
    "colour", "colour2", "colours", "level", "dur",  "attack", "cells", "layer", "at",    "repeat",  "every",
    "from",   "to",      "size",    "near",  "nearx", "depth",  "speed", "dir",   "width", "rate",    "count",
    "turns",  "tail",    "climb",   "ease",  "blend", "loops",  "rps",   "hold",  "inertia", "top",   "mid",
    "bottom", "fade"};
const std::set<std::string> kLights = {"flash", "spot", "ripple", "sweep", "chase", "sparkle",
                                       "orbit", "spin", "cycle",  "spinner", "bed"};
const std::set<std::string> kWaves = {"hit", "thud", "shot", "boing", "crash", "explosion",
                                      "rattle", "road", "engine", "quake", "thunder", "soft"};
const std::set<std::string> kCellWords = {"all", "top",  "middle", "bottom", "front", "centre", "back", "left", "mid",
                                          "right", "ring", "core", "nw", "n", "ne", "w", "c", "e", "sw", "s", "se", "rand"};
const std::set<std::string> kPlaces = {"at", "touch", "step", "none"};

/* Colours must be known without the game's palette: the last choice of a~b always is. */
bool ColourOk(const std::string& spec)
{
    for(const std::string& item : Split(spec, ","))
        for(const std::string& c : Split(Split(item, "~").back(), "|"))
        {
            const bool hex = c.size() == 7 && c[0] == '#' && c.find_first_not_of("0123456789abcdef", 1) == std::string::npos;
            if(!hex && c != "white" && c != "black" && c != "bg" && c != "letter.face")
                return false;
        }
    return true;
}

bool CellsOk(const std::string& spec)
{
    for(const std::string& w : Split(spec, ",+"))
        if(!kCellWords.count(w))
            return false;
    return true;
}

bool WordOk(const std::string& kind, const std::string& word)
{
    const size_t eq = word.find('=');
    if(eq == std::string::npos)
        return false;
    const std::string key = word.substr(0, eq), value = word.substr(eq + 1);
    const bool feel = kind == "fan" || kind == "rumble";
    if(!(feel ? kFeelKeys : kLightKeys).count(key) || value.empty())
        return false;
    if(key == "wave")
        return value.rfind("amBX_", 0) == 0 && kWaves.count(value.substr(5));
    if(key == "from" || key == "to" || key == "pan")
        return value.rfind("hook.", 0) == 0 || kPlaces.count(value) || CellsOk(value);
    if(key == "cells")
        return CellsOk(value);
    if(key == "colour" || key == "colour2" || key == "colours" || (kind == "bed" && (key == "top" || key == "mid" || key == "bottom")))
        return ColourOk(value);
    if(key == "layer" || key == "dir" || key == "ease")
        return true;
    return value.find_first_not_of("0123456789.+-vP") == std::string::npos;
}

std::vector<Rule> ReadRules(const std::filesystem::path& file)
{
    std::vector<Rule> rules;
    std::ifstream in(file);
    std::string line, scene;
    while(std::getline(in, line))
    {
        std::istringstream words(line);
        std::vector<std::string> w;
        for(std::string s; words >> s && s[0] != '#';)
            w.push_back(s);
        if(w.empty())
            continue;
        if(w[0] == "scene")
        {
            scene = w[1];
            continue;
        }
        const bool feel = w[0] == "feel";
        if(feel)
            w.erase(w.begin());
        if(w[0] == "on" || w[0] == "roll")
        {
            Rule r;
            r.file = file.filename().string();
            r.scene = scene;
            r.pattern = w[1];
            r.rolling = w[0] == "roll";
            r.feel = feel;
            for(size_t k = 2; k < w.size(); ++k)
            {
                if(w[k].rfind("min=", 0) == 0)
                    r.vmin = (float)std::atof(w[k].c_str() + 4);
                else if(w[k].rfind("max=", 0) == 0)
                    r.vmax = (float)std::atof(w[k].c_str() + 4);
                else if(w[k].rfind("gap=", 0) != 0)
                    Check((r.file + ": " + line).c_str(), false);
            }
            rules.push_back(r);
            continue;
        }
        const bool feel_step = w[0] == "fan" || w[0] == "rumble";
        bool ok = !rules.empty() && rules.back().feel == feel_step && (feel_step || kLights.count(w[0]));
        for(size_t k = 1; k < w.size(); ++k)
            ok = ok && WordOk(w[0], w[k]);
        if(!ok)
            Check((file.filename().string() + ": " + line).c_str(), false);
        if(!rules.empty())
            rules.back().kinds.push_back(w[0]);
    }
    return rules;
}

/* An event that matches the pattern, and the lines the game would send for it. */
void PlayRule(const Rule& r)
{
    std::string ev = r.pattern;
    const size_t star = ev.find('*');
    if(star != std::string::npos)
        ev.replace(star, 1, ev[star ? star - 1 : 0] == '.' ? "1" : "");
    if(ev == "t.intro")
        ev = "table.intro";
    Send("T -0.5 0");
    Send("G SomePart");
    Send("C ff8000");
    const bool begins = ev.size() > 6 && ev.compare(ev.size() - 6, 6, ".start") == 0;
    if(begins)
        ev.resize(ev.size() - 6);
    if(ev.rfind("phase.", 0) == 0)
        Send("P " + ev.substr(8) + " 90");
    else if(ev.rfind("grab.", 0) == 0)
        Send("G " + ev.substr(5) + "Part");
    else if(ev.rfind("release.", 0) == 0)
        Send("U " + ev.substr(8));
    else if(ev.rfind("set.", 0) == 0 || ev == "tap")
        return;
    else if(ev.rfind("drag.", 0) == 0)
    {
        Send("G " + ev.substr(5));
        Hold("D 0.9", 1);
    }
    else if((r.rolling || begins) && ev.rfind("hook.", 0) == 0)
        Hold("M " + ev + " 0.9 -0.5 0 ff8000", 1);
    else if(r.rolling || begins)
        Hold("R " + ev + " 0.9", 1);
    else
        Send("E " + ev + " 0.9");
    Run(1.5);
    Send("L");
}

void EveryRule(const std::filesystem::path& folder)
{
    std::vector<Rule> rules;
    for(char c = 'A'; c <= 'Z'; ++c)
    {
        const std::vector<Rule> more = ReadRules(folder / "fx" / (std::string(1, c) + ".fx"));
        Check((std::string("letter ") + c + " has its own lights and feel").c_str(),
              more.size() > 8 && std::any_of(more.begin(), more.end(), [](const Rule& r) { return r.feel; }) &&
                  std::all_of(more.begin(), more.end(), [c](const Rule& r) { return r.scene == std::string(1, c); }));
        rules.insert(rules.end(), more.begin(), more.end());
    }
    const std::vector<Rule> common = ReadRules(folder / "fx" / "common.fx");
    rules.insert(rules.end(), common.begin(), common.end());

    int silent = 0;
    bool rests = true;
    for(const Rule& r : rules)
    {
        if(r.kinds.empty() || r.pattern == "tap" || r.pattern.rfind("set.", 0) == 0)
            continue;
        Letter(r.scene == "*" ? "A" : r.scene);
        PlayRule(r);
        const bool wind = std::max(g_heard.left_fan, g_heard.right_fan) > 0;
        const bool rumble = std::max(g_heard.left_rumble, g_heard.right_rumble) > 0;
        bool ok = r.feel || g_heard.light > 0.05f;
        for(const std::string& k : r.kinds)
            ok = ok && (k != "fan" || wind) && (k != "rumble" || rumble);
        if(!ok)
        {
            printf("  %s: nothing from \"%s\"\n", r.file.c_str(), r.pattern.c_str());
            ++silent;
        }
        Run(5);
        for(int s = 0; s < MetaEngine::kSpots; ++s)
            rests = rests && g_out.fan[s] == 0 && g_out.rumble[s].level == 0;
    }
    printf("  %d rules\n", (int)rules.size());
    Check("every rule does something", silent == 0);
    Check("fan and rumble always come to rest", rests);
}

/* ---- What it should feel and look like ----------------------------------------------------- */

void Sides()
{
    Letter("E");
    Hold("M hook.elephant 0.6 -0.9 0", 1);
    const Heard left = g_heard;
    Letter("E");
    Hold("M hook.elephant 0.6 0.9 0", 1);
    Check("elephant on the left: rumble left", left.left_rumble > 0.2f && left.right_rumble < left.left_rumble * 0.4f);
    Check("elephant on the right: rumble right", g_heard.right_rumble > 0.2f && g_heard.left_rumble < g_heard.right_rumble * 0.4f);

    Letter("E");
    Hold("M hook.elephant 0.6 -0.9 0", 0.4);
    Listen();
    for(int k = 0; k <= 25; ++k)
        Hold("M hook.elephant 0.6 " + std::to_string(-0.9 + k * 0.072) + " 0", 0.04);
    Check("dragged across, the rumble goes with it", g_out.rumble[5].level > g_out.rumble[3].level * 2);
    Check("and so does its light", Luminance(g_out.light[9 + 2]) > Luminance(g_out.light[9 + 0]) * 1.3f);

    Letter("W");
    Send("A 0.9 0.8");
    Send("E wagon.wheel.collide 1");
    Run(0.5);
    Check("a wheel bumps on its own side", g_heard.right_rumble > g_heard.left_rumble * 2);
}

/* The game keeps reporting sounds at no volume; those must not show. */
void Silence()
{
    Letter("F");
    Hold("R feathers.ruffle 0", 1);
    Hold("R foot.bend 0", 1);
    Check("a sound at no volume shows nothing", g_heard.light < 0.05f && g_heard.left_fan == 0);
    Letter("E");
    Send("E elephant.step.near 0");
    Send("E elephant.step.far 0.5");
    Run(0.6);
    const float far = g_heard.left_rumble;
    Letter("E");
    Send("E elephant.step.near 1");
    Send("E elephant.step.far 0");
    Run(0.6);
    Check("a far elephant steps softly, a near one hard", far > 0 && far < 0.3f && g_heard.left_rumble > 0.5f);
    Letter("R");
    Send("E robot.step 0.4");
    Send("E robot.collision 0.1");
    Run(0.6);
    const float step = g_heard.left_rumble;
    Letter("R");
    Send("E robot.collision 0.5");
    Run(0.6);
    Check("a robot step is no crash", step > 0 && step < g_heard.left_rumble);
}

void Ball()
{
    for(const char* letter : {"I", "N"})
    {
        Letter(letter);
        Hold("M hook.inflate 0.1 0 0", 0.4);
        const float begin = g_heard.left_rumble;
        for(int k = 0; k < 20; ++k)
            Hold("M hook.inflate " + std::to_string(0.1 + k * 0.045) + " 0 0", 0.04);
        Check("inflating: a light rumble that grows, no wind",
              begin > 0 && g_heard.left_rumble > begin * 1.5f && g_heard.left_rumble < 0.5f && g_heard.left_fan == 0);
        Run(6);
        Listen();
        Hold("M hook.deflate 0.8 0 0", 0.6);
        Check("deflating: air, no rumble", g_heard.left_fan > 0.4f && g_heard.left_rumble == 0);
    }
}

void Colours()
{
    Letter("G");
    Send("C 0066ec");
    Send("A -0.5 0.9");
    Send("E flower.pluck.left 1");
    Run(3);
    Check("a blue flower turns the room blue", g_heard.sum.b > g_heard.sum.r * 3 && g_heard.sum.b > g_heard.sum.g * 1.5f);
    Letter("G");
    Send("C b91e5f");
    Send("A 0.5 0.9");
    Send("E flower.pluck.right 1");
    Run(3);
    Check("a red one red", g_heard.sum.r > g_heard.sum.b * 1.3f && g_heard.sum.r > g_heard.sum.g * 3);

    Letter("X");
    Send("C fd4647");
    Send("A -0.9 0");
    Send("E xylophone.hit.10 1");
    Run(0.3);
    const MetaEngine::Rgb low = g_out.light[9], other = g_out.light[9 + 2];
    Check("a low bar: red on the left", low.r > 0.5f && low.r > low.b * 2 && other.r < low.r * 0.5f);

    Letter("D");
    Send("B 02b0fa");
    Run(3);
    Check("the sky follows the game's", g_out.light[0].b > 0.1f && g_out.light[0].b > g_out.light[0].r * 3);
}

/* An effects file made to flash, at every speed: no light may flash more than three times in a
   second whatever a file asks for. */
void HostileFile()
{
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "metamorphabet_test_hostile.fx";
    std::ofstream(file) << "on white\n  flash colour=white dur=0.6 attack=0.05\n"
                           "on black\n  flash colour=black dur=0.6 attack=0.05\n"
                           "on red\n  flash colour=#ff0000 dur=0.25 attack=0.05\n";
    Check("a file made to flash loads", MetaEngine::LoadFx(file.string()) == 3);
    int most = 0;
    for(const char* other : {"black", "red"})
        for(int half = 2; half <= 25; ++half)
        {
            g_most_flashes = 0;
            for(double t = 0; t < 6; t += 2 * half * kFrame)
            {
                Send("E white 1");
                Run(half * kFrame);
                Send(std::string("E ") + other + " 1");
                Run(half * kFrame);
            }
            most = std::max(most, g_most_flashes);
            Run(2);
        }
    printf("  worst case: %d flashes in a second\n", most);
    Check("at most three flashes in any second", most >= 1 && most <= 3);
    g_most_flashes = 0;
    std::filesystem::remove(file);
}

void Soft()
{
    Check("no effect of the mod flashed more than three times in a second", g_most_flashes <= 3);
    float fastest = 0;
    Letter("K");
    Send("E knight.visor.hit 1");
    for(int k = 0; k < 60; ++k)
    {
        const MetaEngine::Output was = g_out;
        Run(kFrame);
        for(int i = 0; i < MetaEngine::kCells; ++i)
            fastest = std::max(fastest, std::fabs(Luminance(g_out.light[i]) - Luminance(was.light[i])));
    }
    printf("  fastest change: %.3f in one frame\n", fastest);
    Check("even a hit comes up softly", fastest < 0.12f);
}

void NotInFront()
{
    Letter("Q");
    Hold("R hook.quake 1", 0.5);
    Run(2, false);
    bool dark = true;
    for(int i = 0; i < MetaEngine::kCells; ++i)
        dark = dark && Luminance(g_out.light[i]) < 0.01f;
    for(int s = 0; s < MetaEngine::kSpots; ++s)
        dark = dark && g_out.fan[s] == 0 && g_out.rumble[s].level == 0;
    Check("dark and still when the game is not in front", dark);

    Letter("Q");
    Hold("R hook.quake 1", 1);
    const float fresh = g_out.rumble[0].level;
    Hold("R hook.quake 1", 8);
    Check("a long shake gets softer", fresh > 0.4f && g_out.rumble[0].level < fresh * 0.6f);

    for(const char* line : {"", "S", "P", "E", "R", "M", "M x", "A nan inf", "C zz", "B", "T 9 -9", "X", "D", "G", "U", "?"})
        Send(line);
    Run(0.1);
    Check("a broken line does no harm", true);
}

} // namespace

int main(int argc, char** argv)
{
    if(argc < 2)
        return 2;
    const std::filesystem::path folder = argv[1];
    HostileFile();
    Check("the effects load", MetaEngine::LoadFx((folder / "metamorphabet.fx").string()) > 400);
    EveryRule(folder);
    Sides();
    Silence();
    Ball();
    Colours();
    Soft();
    NotInFront();
    return Done();
}
