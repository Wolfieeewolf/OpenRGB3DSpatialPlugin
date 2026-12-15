// SPDX-License-Identifier: GPL-2.0-only

#include "ambx_engine.h"

#include <algorithm>

#include <cctype>
#include <cstring>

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

void Session::RenderMain_()
{
    while(!stop_.load())
    {
        AmbxPlayer::Frame frame;
        {
            std::lock_guard<std::mutex> lock(mu_);
            const double now = NowSec(clock0_);
            ApplyLiveFadesLocked_(now);
            player_.Render(now, frame);
            /* A movie loaded while frozen shows nothing until the game first
             * unfreezes it (Philips sends its first commands then). */
            if(movie_ && !movie_waiting_)
            {
                AmbxPlayer::Frame mf;
                movie_->Render(MovieNowLocked_(now), now, mf);
                AmbxPlayer::MergeFrame(frame, mf);
            }
            OverlayLiveLocked_(frame);
            /* Once everything has ended, still send one dark frame: Philips
             * switches the devices off when the last object ends. */
            const bool output = FrameHasOutput(frame);
            if(output || lit_ || !player_.Empty() || (movie_ && !movie_->Empty()))
                AmbxCube::EmitPlayerFrame(frame);
            lit_ = output;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16)); /* ~60 fps */
    }
}

void Session::EnsureRender_()
{
    if(render_.joinable())
        return;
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
    movie_.reset();
    movie_markup_.clear();
    movie_exps_.clear();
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

AmbxPlayer::SubmitResult Session::Submit(const char* data, std::size_t n)
{
    AmbxPlayer::SubmitResult r;
    {
        std::lock_guard<std::mutex> lock(mu_);
        const double now = NowSec(clock0_);
        r = player_.Submit(data, n, now);
        if(movie_ && movie_dedupe_)
        {
            /* The game sends the movie's own script too: that copy would run on
             * the scene clock, so it lives in the movie only. */
            bool all_movie = !r.experiences.empty();
            for(const std::string& e : r.experiences)
                if(std::find(movie_exps_.begin(), movie_exps_.end(), e) == movie_exps_.end())
                    all_movie = false;
            if(all_movie)
                player_.Retract(r.experiences, {});
        }
        if(movie_)
        {
            /* Its end-of-video retract stops the movie. */
            if(r.retracts > 0)
            {
                movie_->Submit(data, n, MovieNowLocked_(now));
                if(movie_->Empty())
                {
                    movie_.reset();
                    movie_markup_.clear();
                    movie_exps_.clear();
                }
            }
        }
    }
    EnsureRender_();
    return r;
}

AmbxPlayer::SubmitResult Session::Submit(const unsigned char* data, std::size_t n)
{
    return Submit(reinterpret_cast<const char*>(data), n);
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
    return player_.Empty() && (!movie_ || movie_->Empty());
}

void Session::PlayMovie(const char* markup, std::size_t n, bool from_zero)
{
    {
        std::lock_guard<std::mutex> lock(mu_);
        /* A load rewinds to 0 but keeps the frozen state: Philips' engine
         * stays frozen until the game unfreezes (seen in the BBB demo). */
        if(from_zero)
            SetMovieTimeLocked_(NowSec(clock0_), 0.0);
        movie_waiting_ = movie_frozen_;
        movie_markup_.assign(markup ? markup : "", markup ? n : 0);
        movie_ = std::make_unique<AmbxPlayer::Player>();
        movie_->SetFallbackMedia(&player_);
        movie_start_ = MovieNowLocked_(NowSec(clock0_));
        movie_exps_ = movie_->Submit(movie_markup_.data(), movie_markup_.size(), movie_start_).experiences;
        movie_dedupe_ = !from_zero;
        player_.Retract(movie_exps_, {}); /* an early copy (game or demo preload) */
    }
    EnsureRender_();
}

void Session::StopMovie()
{
    std::lock_guard<std::mutex> lock(mu_);
    movie_.reset();
    movie_markup_.clear();
    movie_exps_.clear();
}

std::int64_t Session::MovieTimeMs() const
{
    std::lock_guard<std::mutex> lock(mu_);
    const double t = MovieNowLocked_(NowSec(clock0_));
    return t > 0.0 ? (std::int64_t)(t * 1000.0 + 0.5) : 0;
}

bool Session::SeekMovie(std::int64_t ms, std::int64_t threshold_ms)
{
    if(ms < 0)
        return false;
    std::lock_guard<std::mutex> lock(mu_);
    const double now = NowSec(clock0_);
    const double cur_ms = MovieNowLocked_(now) * 1000.0;
    const double diff = (double)ms - cur_ms;
    if(threshold_ms > 0 && diff <= (double)threshold_ms && diff >= -(double)threshold_ms)
        return false;
    /* A short step back (games keep the clock on their video this way) only
     * moves the clock: objects that ended in that window are not replayed.
     * Longer jumps start the script again, as the player only runs forwards;
     * the new player carries on from what the devices show now. */
    if(diff < -1000.0 && movie_)
    {
        auto fresh = std::make_unique<AmbxPlayer::Player>();
        fresh->SetFallbackMedia(&player_);
        fresh->Submit(movie_markup_.data(), movie_markup_.size(), movie_start_);
        fresh->CarryStateFrom(*movie_, 0.0); /* fades run on real time */
        movie_ = std::move(fresh);
    }
    SetMovieTimeLocked_(now, (double)ms / 1000.0);
    return true;
}

void Session::FreezeMovie(bool frozen)
{
    std::lock_guard<std::mutex> lock(mu_);
    if(frozen == movie_frozen_)
        return;
    const double now = NowSec(clock0_);
    const double t = MovieNowLocked_(now);
    movie_frozen_ = frozen;
    if(!frozen)
        movie_waiting_ = false;
    SetMovieTimeLocked_(now, t);
}

} // namespace AmbxEngine
