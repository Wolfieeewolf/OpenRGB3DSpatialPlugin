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

namespace
{

/* 25 updates a second: each update is three USB packets with 2 ms gaps in the controller. */
constexpr auto kPeriod = std::chrono::milliseconds(40);
constexpr double kStaleSec = 2.5;

/* Compass cells NW0 N1 NE2 / W3 C4 E5 / SW6 S7 SE8. West column drives the left fan and motor,
   east column the right; the centre column (N, C, S) drives both. */
constexpr int kLeft[3]   = {0, 3, 6};
constexpr int kRight[3]  = {2, 5, 8};
constexpr int kCentre[3] = {1, 4, 7};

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

std::mutex                g_mutex;       /* guards everything below */
std::condition_variable   g_wake;
std::thread               g_thread;
bool                      g_quit = false;
OpenRGBPluginAPIInterface* g_api = nullptr;
RGBControllerInterface*   g_kit = nullptr; /* the amBX controller, if found */
bool                      g_paused = false;
bool                      g_need_scan = true;
int                       g_users = 0;
Levels                    g_sent;        /* last levels the controller has */
bool                      g_sent_valid = false;
std::atomic<bool>         g_has_kit{false}; /* for the UI, without waiting on g_mutex */
thread_local bool         t_in_write = false;

double NowSec()
{
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

int ToByte(float v)
{
    return (int)std::lround(std::clamp(v, 0.f, 1.f) * 255.f);
}

/* The kit has plain motors; amBX waveforms are shaped here. speed 0..1 scales the rate. */
float WaveShape(Motor& m, std::uint8_t wave, float speed, double now)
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
        default:
            return 1.f;
    }
}

float SideMax(const std::array<float, 9>& v, const int (&side)[3])
{
    float m = 0.f;
    for(int i = 0; i < 3; ++i)
    {
        m = std::max(m, v[(std::size_t)side[i]]);
        m = std::max(m, v[(std::size_t)kCentre[i]]);
    }
    return m;
}

/* Strongest cell on one side (with the centre column): its rumble level, wave and speed. */
void SideRumble(const GameLightingBridge::LightingSnapshot& s, const int (&side)[3],
                float& level, std::uint8_t& wave, float& speed)
{
    level = 0.f;
    wave = AmbxWave::None;
    speed = 1.f;
    for(int k = 0; k < 6; ++k)
    {
        const std::size_t i = (std::size_t)(k < 3 ? side[k] : kCentre[k - 3]);
        if(s.ambx_rumble[i] > level)
        {
            level = s.ambx_rumble[i];
            wave = s.has_ambx_waveforms ? s.ambx_rumble_wave[i] : (std::uint8_t)AmbxWave::None;
            speed = s.ambx_rumble_speed[i];
        }
    }
}

RGBControllerInterface* FindKit(OpenRGBPluginAPIInterface* api)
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
void SendLocked(const Levels& l)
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

void Run()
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
            l.fan_left = ToByte(SideMax(snap.ambx_fan, kLeft));
            l.fan_right = ToByte(SideMax(snap.ambx_fan, kRight));

            float level, speed;
            std::uint8_t wave;
            SideRumble(snap, kLeft, level, wave, speed);
            if(level > 0.f)
                l.rumble_left = ToByte(level * WaveShape(left_motor, wave, speed, now));
            else
                left_motor.on = false;
            SideRumble(snap, kRight, level, wave, speed);
            if(level > 0.f)
                l.rumble_right = ToByte(level * WaveShape(right_motor, wave, speed, now));
            else
                right_motor.on = false;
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

} // namespace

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
