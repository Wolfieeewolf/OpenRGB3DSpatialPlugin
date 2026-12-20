// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
/*
 * amBX markup player — plays pre-authored amBX experience files (the XML-like
 * "<ambx>" language games send to the amBX engine) without any Philips software.
 *
 * Portable C++17: no Windows, no Qt. Used by the ambxrt shim (IamBX_Event /
 * IamBX_Movie) and by the command-line test player; a future replacement of the
 * amBX COM server can feed it the same text.
 *
 * Model (inferred from shipped game files — the SDK never documented it):
 *   <media>      a library: <asset> (light RGB 0-100 / fan 0-100 / rumble
 *                "waveform intensity speed loop") and <effect> (amBX_fade +
 *                <parameter> time), each bound to one or more <state> labels.
 *   <experience> named, with <level> (low/normal/high/urgent) and <exclusive>;
 *                holds <fragment>s of <object>s. Re-sending an experience name
 *                merges fragments (a fragment of the same name is replaced).
 *   <object>     <state> labels, <location> compass list, <start_time> /
 *                <end_time> | <duration> relative to when the document arrived
 *                ("now", "+hh:mm:ss.cc", "forever"), <importance>, <when>
 *                windows on local time, <repeat><count>N<gap>…, <at_end><retract>.
 *   <retract>    removes experiences / media, or one fragment of them.
 *
 * Output is amBX's 3x3 compass (N at the top, row-major NW N NE / W C E /
 * SW S SE). Markup usually has no heights — EmitPlayerFrame defaults to Every
 * (all bands); OPENRGB_AMBX_MARKUP_HEIGHT can force middle/top/bottom.
 */

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace AmbxPlayer
{

constexpr int kCompassCells = 9;
/** Heights, as amBX names them: layer 0 = top, 1 = middle, 2 = bottom. */
constexpr int kHeightLayers = 3;
/** Lights are kept per compass cell *and* height: index = layer * 9 + compass. */
constexpr int kLightCells = kHeightLayers * kCompassCells;
constexpr std::uint8_t kAllLayers = 0x7;

constexpr int LightCell(int layer, int compass) { return layer * kCompassCells + compass; }

/** Compass cell index (row-major, row 0 = North). */
enum Cell : int
{
    NW = 0, N = 1, NE = 2,
    W = 3, C = 4, E = 5,
    SW = 6, S = 7, SE = 8,
};

struct Rgb
{
    float r = 0.f;
    float g = 0.f;
    float b = 0.f;
};

struct Rumble
{
    std::string waveform; /* e.g. amBX_explosion, amBX_road */
    float intensity = 0.f; /* 0..1 */
    float speed = 1.f;
};

/** One rendered moment. `*_set` is false where nothing in the scene drives that cell.
 *  Lights are per height (kLightCells); fans and rumblers are compass only, as in amBX. */
struct Frame
{
    Rgb light[kLightCells];
    bool light_set[kLightCells] = {};
    int light_rank[kLightCells] = {}; /* higher wins when frames are merged */
    /* What the light is fading to, over how long, and an id that changes each
     * time a new fade starts. The session fades each device from what it shows
     * at that moment, as Philips' engine does (key 0 = show `light` as is). */
    Rgb light_target[kLightCells];
    float light_fade[kLightCells] = {};
    std::uint64_t light_key[kLightCells] = {};

    float fan[kCompassCells] = {};
    bool fan_set[kCompassCells] = {};

    Rumble rumble[kCompassCells];
    bool rumble_set[kCompassCells] = {};

    void Clear();
};

/** Overlay `top` onto `base` cell by cell where `top` is set and ranks at least as high. */
void MergeFrame(Frame& base, const Frame& top);

/** Rank used for direct IamBX_Light colours (normal level, medium importance). */
int DirectLightRank();

struct SubmitResult
{
    bool ok = false;
    std::string error;
    std::vector<std::string> experiences; /* names created or extended */
    std::vector<std::string> media;       /* names created or extended */
    int objects = 0;
    int states = 0;
    int retracts = 0;
};

/** Snappier lights: fades shorter than `below` seconds (the smoothing on realtime
 *  colour streams) are cut to `cap`; longer, deliberate fades are kept.
 *  Process-wide; below <= 0 turns it off (the default). */
void SetQuickFades(double below, double cap);

/** Heights used by lights whose markup names none (bit 0 top, 1 middle, 2 bottom).
 *  Default all three. Process-wide. */
void SetDefaultLayers(std::uint8_t layers);

class Player
{
public:
    Player();
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    /** Apply one markup document at scene time `now` (seconds). */
    SubmitResult Submit(const char* text, std::size_t len, double now);

    /** Remove these experiences / media (what an IamBX_Event::stop needs). */
    void Retract(const std::vector<std::string>& experiences,
                 const std::vector<std::string>& media);

    /** Render the scene at `now` (seconds, never decreasing except after Seek). */
    void Render(double now, Frame& out);

    /** As Render, with light fades timed on `fade_now` (real time) while
     *  objects follow `now` (e.g. a movie clock that freezes and seeks).
     *  Philips hands fades to the devices, which run them in real time. */
    void Render(double now, double fade_now, Frame& out);

    /** When a location (compass cell) last changed in this player. Withdrawn
     *  values stay on a device until its location changes in any player, so a
     *  host running several players shares these after each frame. */
    std::uint64_t TouchedAt(int compass_cell) const;
    void Touch(int compass_cell, std::uint64_t serial);

    /** Drop everything, including media. */
    void Clear();

    /** Media lookups fall back to `other` (e.g. movies using event preload media). */
    void SetFallbackMedia(const Player* other);

    /** Take over `other`'s shown lights, fades and cell holders, as if this
     *  player had been running. `shift` moves the fade clock (0 when fades
     *  run on real time).
     *  Used when a movie seeks back and the script is started again, so the
     *  devices carry on from what they show instead of blinking. Both players
     *  must hold the same markup (cell holders are kept by object number). */
    void CarryStateFrom(const Player& other, double shift);

    bool Empty() const;
    std::size_t ActiveObjectCount() const;

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

/** True when `data` looks like amBX markup text (vs the SDK's binary .amBX_bn). */
bool LooksLikeMarkup(const void* data, std::size_t len);

} // namespace AmbxPlayer
