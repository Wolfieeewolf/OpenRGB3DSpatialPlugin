// SPDX-License-Identifier: GPL-2.0-or-later
// amBX script features, and the typing mistakes in shipped games the player must survive.
#include "../player/ambx_player.h"
#include "../cube/ambx_waveform.h"
#include "check.h"
#include <cstdio>
#include <string>
#include <cmath>
using namespace AmbxPlayer;
static void Sub(Player& p, const std::string& s, double t) { p.Submit(s.data(), s.size(), t); }
static Frame At(Player& p, double t)
{
    Frame f;
    p.Render(t, f);
    return f;
}
static bool Any(const bool* b)
{
    for(int i = 0; i < kCompassCells; i++)
        if(b[i])
            return true;
    return false;
}
static std::string Med(const char* st, const char* type, const char* val)
{
    return std::string("<media>M") + st + "<fragment><asset><state>" + st + "</state><type>" + type + "</type><value>" +
           val + "</value></asset></fragment></media>";
}
static void Scripts()
{
    {
        Player p;
        Sub(p,
            "<ambx> <experience>W <fragment> <object> <state>S</state><location>N NE</location> "
            "<start_time>+00:00:00.00</starttime> <duration>00:00:00.80 </duration> <importance> very_high "
            "</importance> <at_end><retract><experience>W</experience><media>MS</media></retract></at_end> </object> "
            "</fragment> </experience>" +
                Med("S", "amBX_fan", "100") + "</ambx>",
            0);
        Frame a = At(p, .1), b = At(p, 1);
        int n = 0;
        for(bool x : a.fan_set)
            n += x;
        Check("Overlord wind: fan runs at its 2 places", n == 2);
        Check("Overlord wind: stops", !Any(b.fan_set));
    }
    {
        Player p;
        Sub(p,
            "<ambx><experience>Rumble<fragment>RF<object>RO<State>Rst</state><location>Everywhere</"
            "location><start_time>now</start_time><end_time>+00:00:01.00</end_time><importance>low</importance></"
            "object></fragemment></experience></ambx>",
            0);
        Sub(p, "<ambx>" + Med("Rst", "amBX_Rumbler", "amBX_road 40 0.5 1") + "</ambx>", 0);
        Check("Jericho rumble plays", Any(At(p, .2).rumble_set));
        Check("Jericho rumble ends", !Any(At(p, 1.2).rumble_set));
    }
    {
        Player p;
        Sub(p,
            "<ambx><experience>FanExp<fragment><object>F<state>FS</state><start_time>now</"
            "start_time><end_time>forever</end_time><location>Everywhere</location></object></fragment></experience>" +
                Med("FS", "amBX_fan", "60") + "</ambx>",
            0);
        bool on = Any(At(p, .2).fan_set);
        Sub(p, "<ambx><fragment><retract><experience>FanExp</experience><media>Fan</media></retract></fragment></ambx>",
            1);
        Check("Jericho fan stop works", on && !Any(At(p, 1.1).fan_set));
    }
    {
        const char* gun = "<ambx><experience>G<fragment>g<object>o<when>NOT scope then "
                          "<location>N</location><state>L</state></when><start_time>now</start_time><end_time>forever</"
                          "end_time></object></fragment></experience><media>MM<fragment><asset><state>L</"
                          "state><type>amBX_rgb_light</type><value>100 0 0</value></asset></fragment></media></ambx>";
        Player p;
        Sub(p, gun, 0);
        auto lit = [&](double t)
        {
            Frame f = At(p, t);
            bool a = false;
            for(int i = 0; i < kLightCells; i++)
                a |= f.light_set[i] && f.light[i].r > .5f;
            return a;
        };
        bool a = lit(.1);
        Sub(p,
            "<ambx><experience>G<fragment>sc<event> scope <duration> +99:00:00.00 "
            "</duration></event></fragment></experience></ambx>",
            1);
        bool b = lit(1.1);
        Sub(p, "<ambx><retract><experience>G<fragment>sc</fragment></experience></retract></ambx>", 2);
        bool c = lit(2.1);
        Check("scope on hides muzzle light, off brings it back", a && !b && c);
    }
    {
        Player p;
        Sub(p, "ambx>\n<retract><experience>X</experience></retract></ambx>", 0);
        Check("lost first '<' accepted", LooksLikeMarkup("ambx>\n\t<version>", 15));
        Check("other text still refused",
              !LooksLikeMarkup("ambxrt.dll loaded", 17) && !LooksLikeMarkup("scope_play", 10));
    }
    {
        int lo = 0, hi = 0;
        bool in = true;
        double prev = -1;
        int same = 0;
        Player p;
        for(int k = 0; k < 200; k++)
        {
            Sub(p,
                "<ambx><experience>R<fragment><object>o<state>S</state><location>n</location><start_time>now</"
                "start_time><duration>random +00:00:01.00 +00:00:02.00</duration></object></fragment></experience>" +
                    Med("S", "amBX_fan", "50") + "</ambx>",
                k * 10.);
            double e = 0;
            for(double x = 0; x < 9; x += .02)
                if(Any(At(p, k * 10. + x).fan_set))
                    e = x;
            in &= e >= .95 && e <= 2.0;
            (e < 1.5 ? lo : hi)++;
            same += e == prev;
            prev = e;
        }
        Check("random duration stays in range and varies", in && lo > 60 && hi > 60 && same < 20);
    }
    {
        Player p;
        Sub(p,
            "<ambx><experience>S<fragment><object>o<state>R</state><state>IN</state><state>OUT</state><location>n</"
            "location><start_time>now</start_time><end_time>+00:00:04.00</end_time></object></fragment></"
            "experience><media>MM<fragment><asset><state>R</state><type>amBX_rumbler</type><value>amBX_road 100 1 "
            "1</value></asset><effect><state>IN</state><type>amBX_rumbler</type><value>amBX_soft_in</"
            "value><parameter>+00:00:01.00</parameter></effect><effect><state>OUT</state><type>amBX_rumbler</"
            "type><value>amBX_soft_out</value><parameter>+00:00:01.00</parameter></effect></fragment></media></ambx>",
            0);
        auto g = [&](double t)
        {
            Frame f = At(p, t);
            float m = 0;
            for(auto& r : f.rumble)
                m = std::fmax(m, r.intensity);
            return m;
        };
        float a = g(.25), b = g(2), c = g(3.75);
        Check("rumble soft in / out", std::fabs(a - .25f) < .02f && b == 1.f && std::fabs(c - .25f) < .02f);
    }
    {
        Player p;
        Sub(p,
            "<ambx><experience>E<fragment><object>o<state>S</state><location>n</location><start_time>now</"
            "start_time><duration>+00:00:00.45</duration></object><at_end><retract><media>Other</media></retract></"
            "at_end></fragment></experience><media>Other<fragment><asset><state>Z</state><type>amBX_fan</"
            "type><value>50</value></asset></fragment></media><experience>K<fragment><object>k<state>Z</"
            "state><location>s</location><start_time>now</start_time><end_time>forever</end_time></object></fragment></"
            "experience></ambx>",
            0);
        bool a = Any(At(p, .1).fan_set);
        Check("fragment <at_end> runs", a && !Any(At(p, .6).fan_set));
    }
    {
        auto on = [&](const char* cond, double t)
        {
            Player p;
            Sub(p,
                std::string(
                    "<ambx><experience>E<fragment><event>ev<duration>+00:00:05.00</duration></event><object>o<when>") +
                    cond +
                    "<location>n</location><state>S</state></when><start_time>now</start_time><end_time>forever</"
                    "end_time></object></fragment></experience>" +
                    Med("S", "amBX_fan", "50") + "</ambx>",
                0);
            return Any(At(p, t).fan_set);
        };
        Check("after..before", !on("after 1 and before 2 then", .5) && on("after 1 and before 2 then", 1.5) &&
                                   !on("after 1 and before 2 then", 2.5));
        Check("or / xor",
              on("ev or after 9 then", 1) && !on("ev xor before 3 then", 1) && on("ev xor before 3 then", 4));
        Check("not binds first", !on("not ev and before 9 then", 1) && on("not ev and before 9 then", 6));
        Check("two befores = the earlier", !on("before 1 and before 2 then", 1.5));
        Check("empty condition = always", on("", 1));
    }
    {
        Player p;
        auto O = [](const char* n, const char* s, const char* l)
        {
            return std::string("<ambx><experience>") + n + "<fragment>" + n + "_frag<object>o<state>" + s +
                   "</state><location>" + l +
                   "</location><start_time>now</start_time><end_time>forever</end_time></object></fragment></"
                   "experience></ambx>";
        };
        Sub(p, O("HAWX_a", "A", "n"), 0);
        Sub(p, O("HAWX_b", "B", "s"), 0);
        Sub(p, O("keep", "K", "e"), 0);
        Sub(p,
            "<ambx>" + Med("A", "amBX_fan", "50") + Med("B", "amBX_fan", "50") + Med("K", "amBX_fan", "50") + "</ambx>",
            0);
        auto n = [&](double t)
        {
            Frame f = At(p, t);
            int c = 0;
            for(bool x : f.fan_set)
                c += x;
            return c;
        };
        int a = n(.1);
        Sub(p,
            "<ambx><retract><experience> HAWX_a <fragment> HAWX_a_frag </fragment> "
            "<experience>HAWX_b</experience><media>MK</media></retract></ambx>",
            1);
        Check("H.A.W.X. unclosed clean-up list: all of it runs", a == 3 && n(1.1) == 0);
    }
}

static std::string Doc(const char* n, const char* lvl, const char* imp, const char* rgb, const char* ex = "no")
{
    std::string N = n;
    return "<ambx><experience>" + N + "<level>" + lvl + "</level><exclusive>" + ex + "</exclusive><fragment><object>" +
           N + "o<state>" + N +
           "s</state><location>everywhere</location><start_time>+00:00:00.00</start_time><end_time>forever</"
           "end_time><importance>" +
           imp + "</importance></object></fragment></experience><media>" + N + "m<fragment><asset>" + N + "a<value>" +
           rgb + "</value><type>amBX_rgb_light</type><state>" + N +
           "s</state><shareable>yes</shareable></asset></fragment></media></ambx>";
}
static void Level(const char* what, std::initializer_list<std::string> docs, char want)
{
    Player p;
    double t = 0;
    Frame f;
    for(auto& d : docs)
    {
        p.Submit(d.c_str(), d.size(), t);
        p.Render(t, f);
        t += 0.5;
    }
    p.Render(t, f);
    char got = !f.light_set[0]      ? '-'
               : f.light[0].r > .5f ? 'R'
               : f.light[0].g > .5f ? 'G'
               : f.light[0].b > .5f ? 'B'
                                    : '0';
    Check(what, got == want);
}

static void Levels()
{
    auto R = "100 0 0", G = "0 100 0", B = "0 0 100";
    Level("low beats background holder", {Doc("a", "background", "medium", R), Doc("b", "low", "medium", G)}, 'G');
    Level("low min beats background max", {Doc("a", "background", "max", R), Doc("b", "low", "min", G)}, 'G');
    Level("background can't take from low", {Doc("a", "low", "min", R), Doc("b", "background", "max", G)}, 'R');
    Level("missing level = normal > low", {Doc("a", "low", "max", R), Doc("b", "bogus", "min", G)}, 'G');
    Level("same level: holder keeps", {Doc("a", "low", "medium", R), Doc("b", "low", "medium", G)}, 'R');
    Level("urgent > high", {Doc("a", "high", "max", R), Doc("b", "urgent", "min", G)}, 'G');
    Level("excl. normal over low+background",
          {Doc("a", "background", "medium", R), Doc("b", "low", "medium", G), Doc("c", "normal", "min", B, "yes")},
          'B');
    Level("single background shows", {Doc("a", "background", "min", R)}, 'R');
    const char* names[] = {"hit",   "thud",   "explosion", "shot",  "road",   "soft",   "hard",
                           "quake", "engine", "crash",     "boing", "rattle", "thunder"};
    bool ok = true;
    for(int i = 0; i < 13; i++)
        ok &= (int)AmbxWave::FromName((std::string(i % 2 ? "amBX_" : "AMBX_") + names[i]).c_str()) == i + 1;
    Check("every rumble shape has its own number", ok);
}

int main()
{
    Scripts();
    Levels();
    return Done();
}
