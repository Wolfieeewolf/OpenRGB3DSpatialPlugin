// SPDX-License-Identifier: GPL-2.0-or-later
// Shared amBX session: player + live overlay + 33 Hz emit (COM / link / WMP).

#ifndef OPENRGB_AMBX_ENGINE_H
#define OPENRGB_AMBX_ENGINE_H

#include "ambx_cube.h"
#include "../player/ambx_player.h"

#include <map>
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

    /** `conn`: the engine connection that sent it (-1 = unknown). Philips drops
     *  what a connection set up when that connection is released. */
    AmbxPlayer::SubmitResult Submit(const char* data, std::size_t n, int conn = -1);
    AmbxPlayer::SubmitResult Submit(const unsigned char* data, std::size_t n, int conn = -1);

    void LiveSetLight(const char* loc, float r, float g, float b);
    /** Paint by amBX location bitmask (N=1 … C=256; 0 = everywhere). */
    /** `height`: amBX height bits (0 any / 1 every = all layers; 2 top, 4 middle, 8 bottom). */
    void LiveSetLightMask(std::uint32_t loc_mask, float r, float g, float b, std::uint32_t height = 0);
    void LiveSetFan(const char* loc, float intensity);
    void LiveSetRumble(const char* loc, const char* wave, float speed, float intensity);
    void LiveSetFade(const char* loc, float seconds);

    /* ---- Movie: a video's ambience on its own clock (amBX IamBX_Movie). ----
     * Each engine connection (`conn`) has its own movie and movie clock, as in
     * Philips' engine: HH loads FoS_Intro on a second connection while the
     * loading screen still plays on the first, and both run. A game reads the
     * clock once when a video starts (its base), then seeks to base + video
     * position when the two drift apart (TC3: more than 300 ms). */

    /** Start `markup` as the current movie (replaces any movie). `from_zero`: the
     *  movie clock restarts at 0 (a Philips movie load, Send flag 1); otherwise it
     *  starts at the running movie clock (TC3, whose game keeps its own base). */
    void PlayMovie(const char* markup, std::size_t n, bool from_zero = false, int conn = 0);
    /** Movie frozen (Philips op 12, engine slots 10/11): the movie shows
     *  nothing until unfrozen. Its clock keeps running (measured on Philips). */
    void FreezeMovie(bool frozen, int conn = 0);
    /** Movie held (Philips op 11, engine slots 8/9): the devices keep what
     *  the movie showed when the hold began. Its clock keeps running. */
    void HoldMovie(bool held, int conn = 0);
    /** Drop the connection's movie (its clock and freeze/hold state stay). */
    void StopMovie(int conn = 0);
    /** The connection was released: forget its movie, clock and state, and
     *  retract the experiences and media it sent (Philips: Overlord's loading
     *  screen glow ends the moment its connection goes, between levels). */
    void ReleaseMovieConn(int conn);
    /** The movie clock in ms (runs with or without a movie). */
    std::int64_t MovieTimeMs(int conn = 0) const;
    /** Move the movie clock to `ms` when it is more than `threshold_ms` off (Philips: 200).
     *  Returns true when it moved. Backwards replays the movie's script up to `ms`. */
    /** Philips' engine applies every seek exactly, so the default is 0. */
    bool SeekMovie(std::int64_t ms, std::int64_t threshold_ms = 0, int conn = 0);

    bool Empty() const;
    bool Running() const { return render_.joinable(); }

private:
    void EnsureRender_();
    void RenderMain_();
    void ApplyLiveFadesLocked_(double now);
    void OverlayLiveLocked_(AmbxPlayer::Frame& frame) const;
    void ApplyDeviceFadesLocked_(double now, AmbxPlayer::Frame& frame);

    struct Movie
    {
        std::unique_ptr<AmbxPlayer::Player> player;
        std::string markup;
        std::vector<std::string> exps;
        double t0 = 0.0;    /* movie clock = scene clock - t0 */
        double start = 0.0; /* movie clock when the current movie began */
        bool freeze = false; /* op 12: movie dark */
        bool hold = false;   /* op 11: movie output kept */
        bool dedupe = false; /* TC3: the game also sends the movie script itself */
        AmbxPlayer::Frame last_frame; /* what the movie last showed (kept while held) */
        double Now(double now) const { return now - t0; }
        void SetTime(double now, double t) { t0 = now - t; }
        void Drop()
        {
            player.reset();
            markup.clear();
            exps.clear();
            last_frame.Clear();
        }
    };

    AmbxPlayer::Player player_;
    std::map<int, Movie> movies_; /* by engine connection */
    std::map<std::string, int> exp_conn_;   /* experience -> connection that last sent it */
    std::map<std::string, int> media_conn_; /* media -> connection that last sent it */
    bool lit_ = false; /* last emitted frame had output (render thread only) */
    AmbxPlayer::Frame live_{};
    double fade_end_[AmbxPlayer::kLightCells]{};
    float fade_dur_[AmbxPlayer::kLightCells]{};
    float fade_from_[AmbxPlayer::kLightCells][3]{};
    /* Per-device light fade (render thread, under mu_): each new fade starts
     * from what the device shows, whichever source drove it before. */
    struct DeviceFade
    {
        AmbxPlayer::Rgb from, target, shown;
        double t0 = 0.0;
        double dur = 0.0;
        std::uint64_t key = 0;
        bool lit = false;
    };
    DeviceFade dev_fade_[AmbxPlayer::kLightCells];
    mutable std::mutex mu_;
    std::thread render_;
    std::atomic<bool> stop_{true};
    void* wake_ = nullptr; /* Win32 event: a message arrived, render now */
    std::once_flag wake_once_;
    std::chrono::steady_clock::time_point clock0_ = std::chrono::steady_clock::now();
};

} // namespace AmbxEngine

#endif
