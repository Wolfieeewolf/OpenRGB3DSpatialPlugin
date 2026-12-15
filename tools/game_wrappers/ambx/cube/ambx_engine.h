// SPDX-License-Identifier: GPL-2.0-only
// Shared amBX session: player + live overlay + 33 Hz emit (COM / link / WMP).

#ifndef OPENRGB_AMBX_ENGINE_H
#define OPENRGB_AMBX_ENGINE_H

#include "ambx_cube.h"
#include "../player/ambx_player.h"

#include <atomic>
#include <memory>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

namespace AmbxEngine
{

/** Compass name → location bitmask (N/NE/…/EVERYWHERE). Shared by all faces. */
std::uint32_t LocFromName(const char* name);

/**
 * One player + optional live SetLight/Fan/Rumble/Fade overlay, rendered at ~33 Hz
 * onto GW01 + AmbxAux via AmbxCube::EmitPlayerFrame.
 */
class Session
{
public:
    Session() = default;
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    ~Session() { Stop(); }

    void Start();
    void Stop();
    void Clear();
    /** Remove only these experiences / media; everything else the game set up stays. */
    void Retract(const std::vector<std::string>& experiences, const std::vector<std::string>& media);

    AmbxPlayer::SubmitResult Submit(const char* data, std::size_t n);
    AmbxPlayer::SubmitResult Submit(const unsigned char* data, std::size_t n);

    void LiveSetLight(const char* loc, float r, float g, float b);
    /** Paint by amBX location bitmask (N=1 … C=256; 0 = everywhere). */
    /** `height`: amBX height bits (0 any / 1 every = all layers; 2 top, 4 middle, 8 bottom). */
    void LiveSetLightMask(std::uint32_t loc_mask, float r, float g, float b, std::uint32_t height = 0);
    void LiveSetFan(const char* loc, float intensity);
    void LiveSetRumble(const char* loc, const char* wave, float speed, float intensity);
    void LiveSetFade(const char* loc, float seconds);

    /* ---- Movie: a video's ambience on its own clock (amBX IamBX_Movie). ----
     * One continuous movie clock, as Philips' engine has: a game reads it once
     * when a video starts (its base), then seeks to base + video position when
     * the two drift apart (TC3: more than 300 ms). */

    /** Start `markup` as the current movie (replaces any movie). `from_zero`: the
     *  movie clock restarts at 0 (a Philips movie load, Send flag 1); otherwise it
     *  starts at the running movie clock (TC3, whose game keeps its own base). */
    void PlayMovie(const char* markup, std::size_t n, bool from_zero = false);
    /** IamBX_Movie::setFrozen: hold (true) or release (false) the movie clock. */
    void FreezeMovie(bool frozen);
    /** Drop the current movie. */
    void StopMovie();
    /** The movie clock in ms (runs with or without a movie). */
    std::int64_t MovieTimeMs() const;
    /** Move the movie clock to `ms` when it is more than `threshold_ms` off (Philips: 200).
     *  Returns true when it moved. Backwards replays the movie's script up to `ms`. */
    /** Philips' engine applies every seek exactly, so the default is 0. */
    bool SeekMovie(std::int64_t ms, std::int64_t threshold_ms = 0);

    bool Empty() const;
    bool Running() const { return render_.joinable(); }

private:
    void EnsureRender_();
    void RenderMain_();
    void ApplyLiveFadesLocked_(double now);
    void OverlayLiveLocked_(AmbxPlayer::Frame& frame) const;

    double MovieNowLocked_(double now) const { return movie_frozen_ ? movie_frozen_at_ : now - movie_t0_; }
    void SetMovieTimeLocked_(double now, double t)
    {
        movie_t0_ = now - t;
        movie_frozen_at_ = t;
    }

    AmbxPlayer::Player player_;
    std::unique_ptr<AmbxPlayer::Player> movie_;
    std::string movie_markup_;
    std::vector<std::string> movie_exps_;
    double movie_t0_ = 0.0;    /* movie clock = scene clock - movie_t0_ */
    double movie_start_ = 0.0; /* movie clock when the current movie began */
    bool movie_frozen_ = false;
    bool movie_waiting_ = false; /* loaded while frozen, not yet unfrozen */
    bool lit_ = false; /* last emitted frame had output (render thread only) */
    bool movie_dedupe_ = false; /* TC3: the game also sends the movie script itself */
    double movie_frozen_at_ = 0.0;
    AmbxPlayer::Frame live_{};
    double fade_end_[AmbxPlayer::kLightCells]{};
    float fade_dur_[AmbxPlayer::kLightCells]{};
    float fade_from_[AmbxPlayer::kLightCells][3]{};
    mutable std::mutex mu_;
    std::thread render_;
    std::atomic<bool> stop_{true};
    std::chrono::steady_clock::time_point clock0_ = std::chrono::steady_clock::now();
};

} // namespace AmbxEngine

#endif
