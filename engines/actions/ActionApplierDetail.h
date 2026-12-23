// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "ActionApplier.h"
#include "ActionMedia.h"
#include "ActionScript.h"
#include "LEDPosition3D.h"

#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Action
{

class ActionField;
namespace applier_detail
{

std::string ToLower(std::string s);

bool TryGetGlobalLedIndex(RGBControllerInterface* controller,
                          unsigned int zone_idx,
                          unsigned int led_idx,
                          unsigned int* global_idx);

bool LedIndexInList(const std::vector<int>& indices, int value);

bool PackIncludesController(const Pack& pack, RGBControllerInterface* c);

bool LedMatchesTarget(const LEDPosition3D& led,
                      RGBControllerInterface* fallback_controller,
                      const Target& target);

void ApplyToControllerAll(RGBControllerInterface* c,
                          RGBColor color,
                          std::unordered_set<RGBControllerInterface*>* touched);

void ApplyToZone(RGBControllerInterface* c,
                 int zone,
                 RGBColor color,
                 std::unordered_set<RGBControllerInterface*>* touched);

void ApplyToLeds(RGBControllerInterface* c,
                 const std::vector<int>& indices,
                 RGBColor color,
                 std::unordered_set<RGBControllerInterface*>* touched);

void ApplyColorToMappedLed(const LEDPosition3D& led,
                           RGBControllerInterface* fallback_controller,
                           RGBColor color,
                           std::unordered_set<RGBControllerInterface*>* touched);

/** Write one clip's colour for an LED (0..1 per channel, as displayed): blend it over what is there
    from this frame, record its afterglow, and push the result to the mapped controller. */
void PaintClipLed(LEDPosition3D& led,
                  RGBControllerInterface* fallback_controller,
                  const Clip& clip,
                  float r,
                  float g,
                  float b,
                  int now_ms,
                  std::unordered_set<RGBControllerInterface*>* touched);

/** Afterglow left on an LED at now_ms (black when none). Clears expired trails. */
RGBColor TrailGlowAt(LEDPosition3D& led, int now_ms);

/** Wall clock for trails, in ms, fixed for the frame being applied. Trails fade in real
    time, so overlapping packs (each with its own local time) share one clock. */
int TrailClockMs();

struct SampleBounds
{
    float min_x = 0, max_x = 0, min_y = 0, max_y = 0, min_z = 0, max_z = 0;
    bool valid = false;
    /** Set for RoomBox bounds: lets field clips use the room-grid origin-local mapping. */
    const ApplySpatialContext* room_ctx = nullptr;
};

void ExpandBounds(SampleBounds* b, const Vector3D& p);
/** Where p is in the box, 0..1 per axis; in the middle of an axis along which the box is flat. */
Vector3D PlaceInBox(const Vector3D& p, const SampleBounds& box);

using SeqAxesMap = std::unordered_map<ControllerTransform*, std::vector<float>>;

/**
 * One clip at this moment, over everything it lights. Add its devices (and the room, for the grid's
 * picture), Ask, go on with the next clip, and Paint them all in order at the end: the whole frame
 * is then a single trip to the GPU, however many layers a show has.
 */
class ClipBatch
{
public:
    /** `clip` has to outlive this. Bind its origin and prepare its field or picture first. */
    ClipBatch(const Clip& clip, int local_ms);

    void AddDevice(ControllerTransform* transform,
                   const Target& target,
                   const SampleBounds* shared_box,
                   const std::vector<float>* sequence_axes);
    /** Points all over the room grid; after the devices. */
    void AddRoom(const ApplySpatialContext& room);
    /** `output` is this clip's own until Paint. */
    void Ask(EffectGpu::Output& output);
    /** Blend the colours over what is there and give how many LEDs were painted. `overlay` (may be
     *  null) takes the room's points: three floats each, linear light, empty while nothing is lit. */
    int Paint(std::unordered_set<RGBControllerInterface*>* touched, std::vector<float>* overlay);

private:
    enum class Source
    {
        Nothing,
        Field,
        Picture,
        Script,
        Interpreter /* a script while the GPU still compiles it, and where there is no usable GPU */
    };

    void AddFieldPoint(const Vector3D& in_box, bool outside);
    bool ColourAt(std::size_t i, float intensity, float (&rgb)[3]) const;

    const Clip&  clip_;
    int          local_ms_;
    Source       source_ = Source::Nothing;
    ActionField* field_  = nullptr;
    std::vector<LEDPosition3D*>          leds_;
    std::vector<RGBControllerInterface*> controllers_;
    /* The points, LEDs first, in the list for this kind of clip. */
    std::vector<float>               xyz_;
    std::vector<unsigned char>       outside_;
    std::vector<MediaPoint>          media_;
    std::vector<script::GpuLedInput> script_;
    EffectGpu::Output* output_ = nullptr;
    QByteArray         colours_; /* RGBA8 */
};

/** The mix that Paint collected as one layer for the room grid. */
void AppendRoomOverlay(const std::vector<float>& mix, const ApplySpatialContext& room, std::vector<GpuRoomGridOverlayLayer>* out);

void BuildOrderedSequenceLeds(const Pack& pack,
                              const Track& track,
                              std::vector<std::unique_ptr<ControllerTransform>>* transforms,
                              ZoneManager3D* zone_manager,
                              std::vector<std::pair<ControllerTransform*, LEDPosition3D*>>* ordered);

void BuildSequenceAxesMap(const std::vector<std::pair<ControllerTransform*, LEDPosition3D*>>& ordered,
                          SeqAxesMap* out);

} // namespace applier_detail
} // namespace Action
