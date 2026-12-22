// SPDX-License-Identifier: GPL-2.0-or-later

#include "ambx_engine.h"

#include <algorithm>

#include <cctype>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace AmbxEngine
{
namespace
{

double NowSec(const std::chrono::steady_clock::time_point& clock0)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - clock0).count();
}

bool FrameHasOutput(const AmbxPlayer::Frame& frame)
{
    for(int i = 0; i < AmbxPlayer::kLightCells; ++i)
        if(frame.light_set[i])
            return true;
    for(int i = 0; i < AmbxPlayer::kCompassCells; ++i)
    {
        if(frame.fan_set[i] || frame.rumble_set[i])
            return true;
    }
    return false;
}

/** amBX height bits -> player layer bits (top 1, middle 2, bottom 4). */
std::uint8_t LayersFromHeight(std::uint32_t height)
{
    std::uint8_t l = 0;
    if(height & AmbxCube::kHeightTop)
        l |= 1u;
    if(height & AmbxCube::kHeightMiddle)
        l |= 2u;
    if(height & AmbxCube::kHeightBottom)
        l |= 4u;
    return l ? l : AmbxPlayer::kAllLayers; /* any / every height */
}

} // namespace

std::uint32_t LocFromName(const char* name)
{
    if(!name || !name[0])
        return AmbxCube::kLocEverywhere;
    char u[16]{};
    for(int i = 0; name[i] && i < 15; ++i)
        u[i] = (char)std::toupper((unsigned char)name[i]);
    if(!std::strcmp(u, "EVERYWHERE"))
        return AmbxCube::kLocEverywhere;
    if(!std::strcmp(u, "C") || !std::strcmp(u, "CENTER") || !std::strcmp(u, "CENTRE"))
        return AmbxCube::kLocCenter;
    if(!std::strcmp(u, "N") || !std::strcmp(u, "NORTH"))
        return AmbxCube::kLocNorth;
    if(!std::strcmp(u, "NE") || !std::strcmp(u, "NORTHEAST"))
        return AmbxCube::kLocNorthEast;
    if(!std::strcmp(u, "NW") || !std::strcmp(u, "NORTHWEST"))
        return AmbxCube::kLocNorthWest;
    if(!std::strcmp(u, "S") || !std::strcmp(u, "SOUTH"))
        return AmbxCube::kLocSouth;
    if(!std::strcmp(u, "SE") || !std::strcmp(u, "SOUTHEAST"))
        return AmbxCube::kLocSouthEast;
    if(!std::strcmp(u, "SW") || !std::strcmp(u, "SOUTHWEST"))
        return AmbxCube::kLocSouthWest;
    if(!std::strcmp(u, "E") || !std::strcmp(u, "EAST"))
        return AmbxCube::kLocEast;
    if(!std::strcmp(u, "W") || !std::strcmp(u, "WEST"))
        return AmbxCube::kLocWest;
    return AmbxCube::kLocEverywhere;
}

template <typename Fn>
void LiveApplyLoc(const char* loc, Fn&& fn)
{
    int cells[AmbxPlayer::kCompassCells];
    int n = 0;
    AmbxCube::LocationToCompassCells(LocFromName(loc), cells, &n);
    for(int i = 0; i < n; ++i)
        fn(cells[i]);
}

/** Same, for light cells on every height. */
template <typename Fn>
void LiveApplyLocAllHeights(const char* loc, Fn&& fn)
{
    LiveApplyLoc(loc, [&](int c) {
        for(int l = 0; l < AmbxPlayer::kHeightLayers; ++l)
            fn(AmbxPlayer::LightCell(l, c));
    });
}

void Session::ApplyLiveFadesLocked_(double now)
{
    for(int c = 0; c < AmbxPlayer::kLightCells; ++c)
    {
        if(fade_dur_[c] <= 0.f || fade_end_[c] <= 0.0)
            continue;
        if(now >= fade_end_[c])
        {
            live_.light[c] = {};
            live_.light_set[c] = false;
            fade_end_[c] = 0.0;
            fade_dur_[c] = 0.f;
            continue;
        }
        const float rem = (float)(fade_end_[c] - now);
        float u = rem / fade_dur_[c];
        if(u < 0.f)
            u = 0.f;
        if(u > 1.f)
            u = 1.f;
        live_.light[c].r = fade_from_[c][0] * u;
        live_.light[c].g = fade_from_[c][1] * u;
        live_.light[c].b = fade_from_[c][2] * u;
        live_.light_set[c] = true;
    }
}

void Session::OverlayLiveLocked_(AmbxPlayer::Frame& frame) const
{
    /* Live SetLight/SetFan (Zinc extension) is ambient / direct API — must not
     * stomp experience markup (Defender_Firebullet etc.). Experiences use
     * DirectLightRank(); keep live strictly below that. */
    const int live_rank = AmbxPlayer::DirectLightRank() - 1;
    for(int i = 0; i < AmbxPlayer::kLightCells; ++i)
    {
        if(live_.light_set[i] && (!frame.light_set[i] || live_rank >= frame.light_rank[i]))
        {
            frame.light[i] = live_.light[i];
            frame.light_set[i] = true;
            frame.light_key[i] = 0; /* direct colour, already faded */
            frame.light_rank[i] = live_rank;
        }
    }
    for(int i = 0; i < AmbxPlayer::kCompassCells; ++i)
    {
        if(live_.fan_set[i] && !frame.fan_set[i])
        {
            frame.fan[i] = live_.fan[i];
            frame.fan_set[i] = true;
        }
        if(live_.rumble_set[i] && !frame.rumble_set[i])
        {
            frame.rumble[i] = live_.rumble[i];
            frame.rumble_set[i] = true;
        }
    }
}

void Session::ApplyDeviceFadesLocked_(double now, AmbxPlayer::Frame& frame)
{
    for(int c = 0; c < AmbxPlayer::kLightCells; ++c)
    {
        DeviceFade& d = dev_fade_[c];
        if(!frame.light_set[c])
        {
            d = DeviceFade{}; /* nothing drives it: the device goes off */
            continue;
        }
        if(frame.light_key[c] == 0)
        {
            /* Direct colour (live API): shown as is. */
            d.shown = frame.light[c];
            d.key = 0;
            d.lit = true;
            continue;
        }
        if(frame.light_key[c] != d.key)
        {
            d.from = d.lit ? d.shown : AmbxPlayer::Rgb{};
            d.target = frame.light_target[c];
            d.t0 = now;
            d.dur = frame.light_fade[c];
            d.key = frame.light_key[c];
            d.lit = true;
        }
        const double t = d.dur > 0.0 ? std::clamp((now - d.t0) / d.dur, 0.0, 1.0) : 1.0;
        const float u = (float)t;
        d.shown = AmbxPlayer::Rgb{d.from.r + (d.target.r - d.from.r) * u,
                                  d.from.g + (d.target.g - d.from.g) * u,
                                  d.from.b + (d.target.b - d.from.b) * u};
        frame.light[c] = d.shown;
    }
}

namespace
{
/* A steady 60 fps. sleep_for(16 ms) waits a whole 31 ms on Windows' default
 * timer, which halved our frame rate and flattened HH's 40 ms gun flashes. A
 * high-resolution waitable timer keeps the pace without changing the timer
 * resolution of the game's process. */
class FrameClock
{
public:
    FrameClock()
    {
#ifdef _WIN32
        timer_ = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
#endif
        next_ = std::chrono::steady_clock::now();
    }
    ~FrameClock()
    {
#ifdef _WIN32
        if(timer_)
            CloseHandle(timer_);
#endif
    }
    FrameClock(const FrameClock&) = delete;
    FrameClock& operator=(const FrameClock&) = delete;

    /* Waits for the next frame, or less if `wake` is signalled (a message
     * arrived: Philips updates the devices at once, not on its next tick). */
    void Wait(HANDLE wake)
    {
        next_ += std::chrono::microseconds(16667);
        const auto now = std::chrono::steady_clock::now();
        if(next_ < now - std::chrono::milliseconds(100))
            next_ = now; /* fell far behind (debugger, suspend): do not race */
        const auto wait = next_ - now;
        if(wait <= std::chrono::steady_clock::duration::zero())
            return;
#ifdef _WIN32
        if(timer_)
        {
            LARGE_INTEGER due;
            due.QuadPart = -(LONGLONG)(std::chrono::duration_cast<std::chrono::nanoseconds>(wait).count() / 100);
            if(SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE))
            {
                const HANDLE h[2] = {timer_, wake};
                if(WaitForMultipleObjects(wake ? 2 : 1, h, FALSE, INFINITE) == WAIT_OBJECT_0 + 1)
                {
                    CancelWaitableTimer(timer_);
                    next_ = std::chrono::steady_clock::now();
                }
                return;
            }
        }
#endif
        std::this_thread::sleep_until(next_);
    }

private:
#ifdef _WIN32
    HANDLE timer_ = nullptr;
#endif
    std::chrono::steady_clock::time_point next_;
};
} // namespace

void Session::RenderMain_()
{
    FrameClock clock;
    while(!stop_.load())
    {
        AmbxPlayer::Frame frame;
        bool emit = false;
        {
            std::lock_guard<std::mutex> lock(mu_);
            const double now = NowSec(clock0_);
            ApplyLiveFadesLocked_(now);
            /* Held: keep what the movie showed when the hold began (nothing,
             * if it was loaded during the hold). Frozen: the movie is dark.
             * Movies render first so the scene sees their location changes in
             * the same frame (one engine at Philips). */
            for(auto& kv : movies_)
            {
                Movie& m = kv.second;
                if(!m.hold)
                {
                    m.last_frame.Clear();
                    if(m.player)
                        m.player->Render(m.Now(now), now, m.last_frame);
                }
                /* A frozen movie's objects do not touch the scene's locations
                 * (Supreme Commander: the frozen score movie steps round the
                 * sides every 4 s, yet Philips keeps the game's withdrawn black
                 * there until the menu movie restarts). */
                if(m.player && !m.freeze)
                    for(int c = 0; c < AmbxPlayer::kCompassCells; ++c)
                        player_.Touch(c, m.player->TouchedAt(c));
            }
            player_.Render(now, frame);
            bool movies_running = false;
            for(auto& kv : movies_)
            {
                Movie& m = kv.second;
                if(m.player)
                    for(int c = 0; c < AmbxPlayer::kCompassCells; ++c)
                        m.player->Touch(c, player_.TouchedAt(c));
                if(!m.freeze)
                    AmbxPlayer::MergeFrame(frame, m.last_frame);
                movies_running = movies_running || (m.player && !m.player->Empty());
            }
            OverlayLiveLocked_(frame);
            ApplyDeviceFadesLocked_(now, frame);
            /* Once everything has ended, still send one dark frame: Philips
             * switches the devices off when the last object ends. */
            const bool output = FrameHasOutput(frame);
            emit = output || lit_ || !player_.Empty() || movies_running;
            lit_ = output;
        }
        /* Send outside the lock: a slow OpenRGB link must never hold up the
         * game's own Send call (that showed as 0.1–0.7 s stalls). */
        if(emit)
            AmbxCube::EmitPlayerFrame(frame);
        clock.Wait((HANDLE)wake_); /* 60 fps, or at once for a new message */
    }
}

void Session::EnsureRender_()
{
    /* One auto-reset event per Session, kept for its lifetime (the sessions
     * are process globals). */
    std::call_once(wake_once_, [this] { wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr); });
    if(render_.joinable())
    {
        if(wake_)
            SetEvent((HANDLE)wake_);
        return;
    }
    stop_ = false;
    render_ = std::thread([this] { RenderMain_(); });
}

void Session::Start()
{
    EnsureRender_();
}

void Session::Stop()
{
    stop_ = true;
    if(render_.joinable())
        render_.join();
}

void Session::Clear()
{
    std::lock_guard<std::mutex> lock(mu_);
    player_.Clear();
    for(auto& kv : movies_)
        kv.second.Drop();
    live_.Clear();
    for(int i = 0; i < AmbxPlayer::kLightCells; ++i)
    {
        fade_end_[i] = 0.0;
        fade_dur_[i] = 0.f;
    }
}

void Session::Retract(const std::vector<std::string>& experiences, const std::vector<std::string>& media)
{
    std::lock_guard<std::mutex> lock(mu_);
    player_.Retract(experiences, media);
}

AmbxPlayer::SubmitResult Session::Submit(const char* data, std::size_t n, int conn)
{
    AmbxPlayer::SubmitResult r;
    {
        std::lock_guard<std::mutex> lock(mu_);
        const double now = NowSec(clock0_);
        r = player_.Submit(data, n, now);
        if(conn >= 0)
        {
            for(const std::string& e : r.experiences)
                exp_conn_[e] = conn;
            for(const std::string& m : r.media)
                media_conn_[m] = conn;
        }
        for(auto& kv : movies_)
        {
            Movie& m = kv.second;
            if(!m.player)
                continue;
            if(m.dedupe)
            {
                /* The game sends the movie's own script too: that copy would run on
                 * the scene clock, so it lives in the movie only. */
                bool all_movie = !r.experiences.empty();
                for(const std::string& e : r.experiences)
                    if(std::find(m.exps.begin(), m.exps.end(), e) == m.exps.end())
                        all_movie = false;
                if(all_movie)
                    player_.Retract(r.experiences, {});
            }
            /* Retracts reach every movie; its end-of-video retract stops it. */
            if(r.retracts > 0)
            {
                m.player->Submit(data, n, m.Now(now));
                if(m.player->Empty())
                    m.Drop();
            }
        }
    }
    EnsureRender_();
    return r;
}

AmbxPlayer::SubmitResult Session::Submit(const unsigned char* data, std::size_t n, int conn)
{
    return Submit(reinterpret_cast<const char*>(data), n, conn);
}

void Session::LiveSetLight(const char* loc, float r, float g, float b)
{
    float R = r, G = g, B = b;
    if(R > 1.f || G > 1.f || B > 1.f)
    {
        R /= 100.f;
        G /= 100.f;
        B /= 100.f;
    }
    R = AmbxCube::Clamp01(R);
    G = AmbxCube::Clamp01(G);
    B = AmbxCube::Clamp01(B);
    std::lock_guard<std::mutex> lock(mu_);
    LiveApplyLocAllHeights(loc, [&](int c) {
        live_.light[c] = {R, G, B};
        live_.light_set[c] = true;
        live_.light_rank[c] = AmbxPlayer::DirectLightRank() - 1;
        fade_end_[c] = 0.0;
        fade_dur_[c] = 0.f;
    });
    EnsureRender_();
}

void Session::LiveSetLightMask(std::uint32_t loc_mask, float r, float g, float b, std::uint32_t height)
{
    float R = r, G = g, B = b;
    if(R > 1.f || G > 1.f || B > 1.f)
    {
        R /= 100.f;
        G /= 100.f;
        B /= 100.f;
    }
    R = AmbxCube::Clamp01(R);
    G = AmbxCube::Clamp01(G);
    B = AmbxCube::Clamp01(B);
    int cells[AmbxPlayer::kCompassCells];
    int n = 0;
    AmbxCube::LocationToCompassCells(loc_mask, cells, &n);
    const std::uint8_t layers = LayersFromHeight(height);
    std::lock_guard<std::mutex> lock(mu_);
    for(int i = 0; i < n; ++i)
        for(int l = 0; l < AmbxPlayer::kHeightLayers; ++l)
        {
            if(!(layers & (1u << l)))
                continue;
            const int c = AmbxPlayer::LightCell(l, cells[i]);
            live_.light[c] = {R, G, B};
            live_.light_set[c] = true;
            live_.light_rank[c] = AmbxPlayer::DirectLightRank() - 1;
            fade_end_[c] = 0.0;
            fade_dur_[c] = 0.f;
        }
    EnsureRender_();
}

void Session::LiveSetFan(const char* loc, float intensity)
{
    float v = intensity;
    if(v > 1.f)
        v /= 100.f;
    v = AmbxCube::Clamp01(v);
    std::lock_guard<std::mutex> lock(mu_);
    LiveApplyLoc(loc, [&](int c) {
        live_.fan[c] = v;
        live_.fan_set[c] = true;
    });
    EnsureRender_();
}

void Session::LiveSetRumble(const char* loc, const char* wave, float speed, float intensity)
{
    float v = intensity;
    if(v > 1.f)
        v /= 100.f;
    v = AmbxCube::Clamp01(v);
    float sp = speed;
    if(sp > 1.f)
        sp = AmbxCube::Clamp01(sp / 10.f);
    else
        sp = AmbxCube::Clamp01(sp);
    std::lock_guard<std::mutex> lock(mu_);
    LiveApplyLoc(loc, [&](int c) {
        live_.rumble[c].waveform = wave ? wave : "";
        live_.rumble[c].intensity = v;
        live_.rumble[c].speed = sp;
        live_.rumble_set[c] = true;
    });
    EnsureRender_();
}

void Session::LiveSetFade(const char* loc, float seconds)
{
    float t = seconds;
    if(t < 0.f)
        t = 0.f;
    if(t > 30.f)
        t = 30.f;
    const double now = NowSec(clock0_);
    std::lock_guard<std::mutex> lock(mu_);
    LiveApplyLocAllHeights(loc, [&](int c) {
        if(!live_.light_set[c])
            return;
        fade_from_[c][0] = live_.light[c].r;
        fade_from_[c][1] = live_.light[c].g;
        fade_from_[c][2] = live_.light[c].b;
        if(t <= 0.001f)
        {
            live_.light[c] = {};
            live_.light_set[c] = false;
            fade_end_[c] = 0.0;
            fade_dur_[c] = 0.f;
            return;
        }
        fade_dur_[c] = t;
        fade_end_[c] = now + (double)t;
    });
    EnsureRender_();
}

bool Session::Empty() const
{
    std::lock_guard<std::mutex> lock(mu_);
    for(const auto& kv : movies_)
        if(kv.second.player && !kv.second.player->Empty())
            return false;
    return player_.Empty();
}

void Session::PlayMovie(const char* markup, std::size_t n, bool from_zero, int conn)
{
    {
        std::lock_guard<std::mutex> lock(mu_);
        Movie& m = movies_[conn];
        const double now = NowSec(clock0_);
        /* A load rewinds to 0 but keeps the frozen / held state: Philips' engine
         * stays that way until the game lets go (seen in the BBB demo). */
        if(from_zero)
            m.SetTime(now, 0.0);
        m.markup.assign(markup ? markup : "", markup ? n : 0);
        m.player = std::make_unique<AmbxPlayer::Player>();
        m.player->SetFallbackMedia(&player_);
        m.start = m.Now(now);
        m.exps = m.player->Submit(m.markup.data(), m.markup.size(), m.start).experiences;
        m.dedupe = !from_zero;
        m.last_frame.Clear();
        player_.Retract(m.exps, {}); /* an early copy (game or demo preload) */
    }
    EnsureRender_();
}

void Session::StopMovie(int conn)
{
    std::lock_guard<std::mutex> lock(mu_);
    auto it = movies_.find(conn);
    if(it != movies_.end())
        it->second.Drop();
}

void Session::ReleaseMovieConn(int conn)
{
    {
        std::lock_guard<std::mutex> lock(mu_);
        movies_.erase(conn);
        std::vector<std::string> exps, media;
        for(auto it = exp_conn_.begin(); it != exp_conn_.end();)
        {
            if(it->second == conn)
            {
                exps.push_back(it->first);
                it = exp_conn_.erase(it);
            }
            else
                ++it;
        }
        for(auto it = media_conn_.begin(); it != media_conn_.end();)
        {
            if(it->second == conn)
            {
                media.push_back(it->first);
                it = media_conn_.erase(it);
            }
            else
                ++it;
        }
        if(!exps.empty() || !media.empty())
            player_.Retract(exps, media);
    }
    EnsureRender_();
}

std::int64_t Session::MovieTimeMs(int conn) const
{
    std::lock_guard<std::mutex> lock(mu_);
    auto it = movies_.find(conn);
    const double t = it != movies_.end() ? it->second.Now(NowSec(clock0_)) : NowSec(clock0_);
    return t > 0.0 ? (std::int64_t)(t * 1000.0 + 0.5) : 0;
}

bool Session::SeekMovie(std::int64_t ms, std::int64_t threshold_ms, int conn)
{
    if(ms < 0)
        return false;
    std::lock_guard<std::mutex> lock(mu_);
    Movie& m = movies_[conn];
    const double now = NowSec(clock0_);
    const double cur_ms = m.Now(now) * 1000.0;
    const double diff = (double)ms - cur_ms;
    if(threshold_ms > 0 && diff <= (double)threshold_ms && diff >= -(double)threshold_ms)
        return false;
    /* Any step back starts the script again, as the player only runs
     * forwards: Philips replays objects that ended in the skipped window (HH
     * intro: a 0.45 s step back brings an ended fan back on). The new player
     * carries on from what the devices show now. */
    if(diff < 0.0 && m.player)
    {
        auto fresh = std::make_unique<AmbxPlayer::Player>();
        fresh->SetFallbackMedia(&player_);
        fresh->Submit(m.markup.data(), m.markup.size(), m.start);
        fresh->CarryStateFrom(*m.player, 0.0); /* fades run on real time */
        m.player = std::move(fresh);
    }
    m.SetTime(now, (double)ms / 1000.0);
    return true;
}

void Session::FreezeMovie(bool frozen, int conn)
{
    std::lock_guard<std::mutex> lock(mu_);
    movies_[conn].freeze = frozen;
}

void Session::HoldMovie(bool held, int conn)
{
    std::lock_guard<std::mutex> lock(mu_);
    movies_[conn].hold = held;
}

} // namespace AmbxEngine
