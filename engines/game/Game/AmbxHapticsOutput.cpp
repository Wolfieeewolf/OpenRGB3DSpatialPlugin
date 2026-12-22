// SPDX-License-Identifier: GPL-2.0-or-later

#include "AmbxHapticsOutput.h"
#include "GameLightingBridge.h"
#include "../../../integrations/game_wrappers/ambx/cube/ambx_waveform.h"

#include "OpenRGBPluginInterface.h"
#include "RGBController/RGBControllerInterface.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <atomic>
#include <mutex>
#include <thread>

namespace AmbxHapticsOutput
{

/* 25 updates a second: each update is three USB packets with 2 ms gaps in the controller. */
constexpr std::chrono::milliseconds kPeriod{40};
constexpr double kStaleSec = 2.5;

namespace
{

struct Levels
{
    int fan_left = 0;
    int fan_right = 0;
    int rumble_left = 0;
    int rumble_right = 0;

    bool operator==(const Levels& o) const
    {
        return fan_left == o.fan_left && fan_right == o.fan_right &&
               rumble_left == o.rumble_left && rumble_right == o.rumble_right;
    }
    bool operator!=(const Levels& o) const { return !(*this == o); }
    bool Zero() const { return *this == Levels{}; }
};

struct Motor
{
    std::uint8_t wave = AmbxWave::None;
    double onset = 0; /* when this hit began, for knock-shaped waves */
    bool on = false;
};

} // namespace

static std::mutex                g_mutex;       /* guards everything below */
static std::condition_variable   g_wake;
static std::thread               g_thread;
static bool                      g_quit = false;
static OpenRGBPluginAPIInterface* g_api = nullptr;
static RGBControllerInterface*   g_kit = nullptr; /* the amBX controller, if found */
static bool                      g_paused = false;
static bool                      g_need_scan = true;
static int                       g_users = 0;
static Levels                    g_sent;        /* last levels the controller has */
static bool                      g_sent_valid = false;
static std::atomic<bool>         g_has_kit{false}; /* for the UI, without waiting on g_mutex */
/* Fans either side of the screen, rumblers left and right. */
static std::atomic<int>          g_spot[kOutputCount] = {{0}, {2}, {3}, {5}};
static std::atomic<int>          g_strength[kOutputCount] = {{100}, {100}, {100}, {100}};
static thread_local bool         t_in_write = false;

static double NowSec()
{
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

static int ToByte(float v)
{
    return (int)std::lround(std::clamp(v, 0.f, 1.f) * 255.f);
}

/* The kit has plain motors; amBX waveforms are shaped here. speed 0..1 scales the rate. */
static float WaveShape(Motor& m, std::uint8_t wave, float speed, double now)
{
    if(!m.on || wave != m.wave)
    {
        m.on = true;
        m.wave = wave;
        m.onset = now;
    }
    const double age = now - m.onset;
    const double rate = 0.5 + 1.5 * std::clamp(speed, 0.f, 1.f);
    switch(wave)
    {
        case AmbxWave::Hit:
        case AmbxWave::Thud:
        case AmbxWave::Shot:
        case AmbxWave::Explosion:
            /* a knock: hard start, quick decay, then a low hold while the game keeps it on */
            return std::max(0.25f, 1.f - (float)(age * 3.0 * rate));
        case AmbxWave::Road:
            return 0.75f + 0.25f * (float)std::sin(age * rate * 2.0 * 3.14159265 * 6.0);
        case AmbxWave::Soft:
            return 0.6f;
        case AmbxWave::Quake:
        {
            /* uneven ground roll: two slow swells that never line up */
            const double t = age * rate * 2.0 * 3.14159265;
            return 0.7f + 0.2f * (float)std::sin(t * 1.7) + 0.1f * (float)std::sin(t * 4.3);
        }
        case AmbxWave::Engine:
            /* steady throb; the motors update every 40 ms, so stay under 12 Hz */
            return 0.7f + 0.3f * (float)std::sin(age * rate * 2.0 * 3.14159265 * 4.0);
        case AmbxWave::Crash:
            /* one big impact that dies away slower than a knock */
            return std::max(0.2f, 1.f - (float)(age * 0.8 * rate));
        case AmbxWave::Boing:
        {
            /* a spring: bounces that get weaker */
            const double t = age * rate;
            const double fade = std::max(0.0, 1.0 - t * 0.7);
            return std::max(0.15f, (float)(fade * (0.6 + 0.4 * std::cos(t * 2.0 * 3.14159265 * 4.0))));
        }
        case AmbxWave::Rattle:
            /* loose parts shaking: on, off, on, off */
            return std::sin(age * rate * 2.0 * 3.14159265 * 4.5) >= 0.0 ? 1.f : 0.35f;
        case AmbxWave::Thunder:
        {
            /* a low growl builds, one crack, then it rolls away */
            const double t = age * rate;
            if(t < 0.4)
                return 0.3f + 0.4f * (float)(t / 0.4);
            const double roll = 0.75 + 0.25 * std::sin((t - 0.4) * 2.0 * 3.14159265 * 1.9);
            return std::max(0.2f, (float)((1.0 - (t - 0.4) * 0.45) * roll));
        }
        default:
            return 1.f;
    }
}

static float Strength(Output output)
{
    return g_strength[output].load() / 100.f;
}

static int FanLevel(const GameLightingBridge::LightingSnapshot& s, Output fan)
{
    const int cell = StrongestCell(s.ambx_fan, g_spot[fan].load(), kFanReach);
    return cell < 0 ? 0 : ToByte(s.ambx_fan[(std::size_t)cell] * Strength(fan));
}

static int RumbleLevel(const GameLightingBridge::LightingSnapshot& s, Output rumbler, Motor& motor, double now)
{
    const int cell = StrongestCell(s.ambx_rumble, g_spot[rumbler].load(), kRumbleReach);
    if(cell < 0)
    {
        motor.on = false;
        return 0;
    }
    const std::size_t i = (std::size_t)cell;
    const std::uint8_t wave = s.has_ambx_waveforms ? s.ambx_rumble_wave[i] : (std::uint8_t)AmbxWave::None;
    return ToByte(s.ambx_rumble[i] * WaveShape(motor, wave, s.ambx_rumble_speed[i], now) * Strength(rumbler));
}

static RGBControllerInterface* FindKit(OpenRGBPluginAPIInterface* api)
{
    if(!api)
        return nullptr;
    for(RGBControllerInterface* c : api->GetRGBControllers())
    {
        if(!c)
            continue;
        try
        {
            const nlohmann::json schema = c->GetDeviceSpecificConfigurationSchema();
            if(schema.contains("fan_left") && schema.contains("fan_right") &&
               schema.contains("rumble_left") && schema.contains("rumble_right"))
                return c;
        }
        catch(...)
        {
        }
    }
    return nullptr;
}

/* Caller holds g_mutex. */
static void SendLocked(const Levels& l)
{
    if(!g_kit)
        return;
    if(g_sent_valid && l == g_sent)
        return;
    t_in_write = true;
    g_kit->SetDeviceSpecificConfiguration({{"fan_left", l.fan_left},
                                           {"fan_right", l.fan_right},
                                           {"rumble_left", l.rumble_left},
                                           {"rumble_right", l.rumble_right}});
    t_in_write = false;
    g_sent = l;
    g_sent_valid = true;
}

static void Run()
{
    Motor left_motor, right_motor;
    std::uint64_t rev = ~0ull;
    GameLightingBridge::LightingSnapshot snap;
    double last_data = 0.0;

    std::unique_lock<std::mutex> lock(g_mutex);
    while(!g_quit)
    {
        g_wake.wait_for(lock, kPeriod);
        if(g_quit)
            break;
        if(g_paused)
            continue;
        if(g_need_scan)
        {
            g_kit = FindKit(g_api);
            g_has_kit = g_kit != nullptr;
            g_sent_valid = false;
            g_need_scan = false;
        }
        if(!g_kit)
            continue;

        const double now = NowSec();
        const std::uint64_t r = GameLightingBridge::DataRevision();
        if(r != rev)
        {
            snap = GameLightingBridge::GetSnapshot();
            rev = r;
            last_data = now;
        }
        /* Feed gone quiet (sender closed or crashed): no fan or rumble left running.
         * Senders refresh at least once a second, so 2.5 s means it is gone. */
        const bool stale = now - last_data > kStaleSec;

        Levels l;
        if(g_users > 0 && snap.has_ambx_aux && !stale)
        {
            l.fan_left = FanLevel(snap, LeftFan);
            l.fan_right = FanLevel(snap, RightFan);
            l.rumble_left = RumbleLevel(snap, LeftRumbler, left_motor, now);
            l.rumble_right = RumbleLevel(snap, RightRumbler, right_motor, now);
        }
        else
        {
            left_motor.on = right_motor.on = false;
        }

        /* Nothing sent yet and nothing to say: leave the kit alone. */
        if(!g_sent_valid && l.Zero())
            continue;
        SendLocked(l);
    }

    /* clean end: fans and rumble off */
    if(g_kit && !g_paused)
    {
        g_sent_valid = false;
        SendLocked(Levels{});
    }
    g_kit = nullptr;
    g_has_kit = false;
}

void Start(OpenRGBPluginAPIInterface* api)
{
    Stop();
    std::lock_guard<std::mutex> lock(g_mutex);
    g_api = api;
    g_quit = false;
    g_paused = false;
    g_need_scan = true;
    g_sent_valid = false;
    g_thread = std::thread(Run);
}

void Stop()
{
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if(!g_thread.joinable())
            return;
        g_quit = true;
    }
    g_wake.notify_all();
    g_thread.join();
    std::lock_guard<std::mutex> lock(g_mutex);
    g_api = nullptr;
}

void AddUser()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    ++g_users;
}

void RemoveUser()
{
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if(g_users > 0)
            --g_users;
    }
    g_wake.notify_all(); /* zero promptly when the last user goes */
}

bool HasKit()
{
    return g_has_kit;
}

void SetPlace(int output, Place place)
{
    if(output < 0 || output >= kOutputCount)
        return;
    g_spot[output] = std::clamp(place.spot, kSpotOff, kSpotAnywhere);
    g_strength[output] = std::clamp(place.strength, 0, 100);
}

Place GetPlace(int output)
{
    if(output < 0 || output >= kOutputCount)
        return Place{};
    return Place{g_spot[output].load(), g_strength[output].load()};
}

bool InOwnWrite()
{
    return t_in_write;
}

void Pause()
{
    /* Taking the mutex waits out any send in progress; after this the pointer is gone. */
    std::lock_guard<std::mutex> lock(g_mutex);
    g_paused = true;
    g_kit = nullptr;
    g_has_kit = false;
    g_sent_valid = false;
}

void Resume()
{
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_paused = false;
        g_need_scan = true;
    }
    g_wake.notify_all();
}

} // namespace AmbxHapticsOutput
