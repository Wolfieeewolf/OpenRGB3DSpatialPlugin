// SPDX-License-Identifier: GPL-2.0-only
// Command-line amBX markup player: test the player on real files, print what it
// renders, and optionally stream it to OpenRGB (GW01 :9877) in real time.
//
//   ambx_play [options] file[@seconds] [file[@seconds] ...]
//     --udp            send frames to the Game wrapper capture effect (real time)
//     --fps N          render rate (default 30)
//     --seconds S      how long to run (default: until the scene is empty, max 60)
//     --quiet          only print the summary
//
// Files are plain amBX markup (decode scrambled game files first).

#include "ambx_player.h"

#ifdef AMBX_PLAY_UDP
#include "../../common/gw_udp_emit.h"
#endif

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace
{

struct Cue
{
    std::string path;
    double at = 0.0;
    std::string text;
    bool sent = false;
};

std::uint32_t ToColorRef(const AmbxPlayer::Rgb& c)
{
    auto ch = [](float v) { return (std::uint32_t)std::lround(std::fmin(std::fmax(v, 0.f), 1.f) * 255.f); };
    return ch(c.r) | (ch(c.g) << 8) | (ch(c.b) << 16);
}

std::string Describe(const AmbxPlayer::Frame& f)
{
    static const char* names[9] = {"NW", "N", "NE", "W", "C", "E", "SW", "S", "SE"};
    std::ostringstream os;
    for(int i = 0; i < 9; ++i)
    {
        if(f.light_set[i] && (f.light[i].r > 0.002f || f.light[i].g > 0.002f || f.light[i].b > 0.002f))
        {
            const std::uint32_t c = ToColorRef(f.light[i]);
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%s=%02X%02X%02X ", names[i], c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF);
            os << buf;
        }
    }
    for(int i = 0; i < 9; ++i)
        if(f.fan_set[i])
        {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "fan%s=%.0f%% ", names[i], f.fan[i] * 100.f);
            os << buf;
        }
    for(int i = 0; i < 9; ++i)
        if(f.rumble_set[i])
        {
            os << "rumble" << names[i] << '=' << f.rumble[i].waveform << '@' << (int)std::lround(f.rumble[i].intensity * 100.f)
               << "% ";
        }
    std::string s = os.str();
    return s.empty() ? std::string("(dark)") : s;
}

} // namespace

int main(int argc, char** argv)
{
    bool udp = false;
    bool quiet = false;
    double fps = 30.0;
    double seconds = -1.0;
    std::vector<Cue> cues;

    for(int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if(a == "--udp")
            udp = true;
        else if(a == "--quiet")
            quiet = true;
        else if(a == "--fps" && i + 1 < argc)
            fps = std::atof(argv[++i]);
        else if(a == "--seconds" && i + 1 < argc)
            seconds = std::atof(argv[++i]);
        else if(!a.empty() && a[0] == '-')
        {
            std::fprintf(stderr, "unknown option %s\n", a.c_str());
            return 2;
        }
        else
        {
            Cue c;
            const std::size_t at = a.rfind('@');
            c.path = at == std::string::npos ? a : a.substr(0, at);
            c.at = at == std::string::npos ? 0.0 : std::atof(a.c_str() + at + 1);
            std::ifstream in(c.path, std::ios::binary);
            if(!in)
            {
                std::fprintf(stderr, "cannot open %s\n", c.path.c_str());
                return 2;
            }
            c.text.assign(std::istreambuf_iterator<char>(in), {});
            cues.push_back(std::move(c));
        }
    }
    if(cues.empty())
    {
        std::fprintf(stderr, "usage: ambx_play [--udp] [--fps N] [--seconds S] [--quiet] file[@t] ...\n");
        return 2;
    }
#ifndef AMBX_PLAY_UDP
    if(udp)
    {
        std::fprintf(stderr, "built without UDP support\n");
        return 2;
    }
#endif
    if(fps <= 0.0)
        fps = 30.0;

    AmbxPlayer::Player player;
    AmbxPlayer::Frame frame;
    std::string last;
    int changes = 0;
    int lit_frames = 0;
    double last_cue = 0.0;
    for(const Cue& c : cues)
        last_cue = std::fmax(last_cue, c.at);
    const double limit = seconds > 0.0 ? seconds : 60.0;
    const double step = 1.0 / fps;
    const auto wall0 = std::chrono::steady_clock::now();

    for(int n = 0;; ++n)
    {
        const double t = n * step;
        if(t > limit)
            break;
        for(Cue& c : cues)
        {
            if(c.sent || t + 1e-9 < c.at)
                continue;
            c.sent = true;
            const AmbxPlayer::SubmitResult r = player.Submit(c.text.data(), c.text.size(), t);
            std::printf("%8.2fs  submit %s: %s objects=%d states=%d retracts=%d%s%s\n",
                        t,
                        c.path.c_str(),
                        r.ok ? "ok" : "FAILED",
                        r.objects,
                        r.states,
                        r.retracts,
                        r.error.empty() ? "" : " ",
                        r.error.c_str());
        }
        player.Render(t, frame);
        const std::string d = Describe(frame);
        bool any = false;
        for(int i = 0; i < 9; ++i)
            any = any || (frame.light_set[i] && ToColorRef(frame.light[i]) != 0u);
        lit_frames += any ? 1 : 0;
        if(d != last)
        {
            ++changes;
            if(!quiet)
                std::printf("%8.2fs  %s\n", t, d.c_str());
            last = d;
        }
#ifdef AMBX_PLAY_UDP
        if(udp)
        {
            std::uint32_t grid[27];
            for(int layer = 0; layer < 3; ++layer)
                for(int i = 0; i < 9; ++i)
                    grid[layer * 9 + i] = frame.light_set[i] ? ToColorRef(frame.light[i]) : 0u;
            GwUdp::SetDeviceGridColorRef(GwUdp::DeviceId::Keyboard, grid, 9, 3, "amBX");
            GwUdp::FlushDevices("ambx_play");
            std::this_thread::sleep_until(wall0 + std::chrono::duration<double>(t + step));
        }
#endif
        if(seconds <= 0.0 && t >= last_cue && player.Empty())
            break;
    }
#ifdef AMBX_PLAY_UDP
    if(udp)
        GwUdp::ClearDevices();
#endif
    std::printf("done: %d changes, %.1fs lit, %zu objects left\n", changes, lit_frames * step, player.ActiveObjectCount());
    return 0;
}
