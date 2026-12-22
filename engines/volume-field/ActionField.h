// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "Action.h"

#include <memory>
#include <mutex>
#include <string>

class QString;
class SpatialVolumeFieldAssist;

namespace Action
{

struct FieldRgb
{
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;

    float Peak() const;
};

/**
 * One kind of GPU field a clip can show (toolbox shader, particles, ribbons, built-in):
 * a volumeMain body with its params, sampled at the LEDs. PrepareForClip, then
 * EvaluateAtPoints for all points at once. No CPU fallback: without the GPU it stays dark.
 */
class ActionField
{
public:
    ActionField();
    virtual ~ActionField();
    ActionField(const ActionField&) = delete;
    ActionField& operator=(const ActionField&) = delete;

    /** True if the effect draws with this kind of field. */
    virtual bool Uses(const std::string& effect_id) const = 0;
    /** Load the clip's shader and this moment's params. */
    virtual bool PrepareForClip(const Clip& clip, int local_ms) = 0;
    /** Forget the shader (the toolbox was read again). */
    virtual void Reset();

    void SetOrigin01(const ClipOrigin01& origin);
    bool IsAvailable() const;

    /** The field at each room-normalized XYZ (interleaved in and out). */
    bool EvaluateAtPoints(const float* xyz01, int count, float* out_rgb);
    /** One point; costs a GPU round trip, so batch where you can. */
    FieldRgb Sample01(float nx, float ny, float nz);

protected:
    /** Set the shader when `body_id` changed, then its params. Call with mutex_ held. */
    bool Prepare(const std::string& body_id, const QString& body, float time_sec, const float* params, int count);
    /** From a room point to the point the shader sees. */
    virtual float MapAxis(float room01, float origin01) const;

    mutable std::mutex mutex_;
    ClipOrigin01       origin_;

private:
    std::unique_ptr<SpatialVolumeFieldAssist> assist_;
    std::string loaded_id_;
    bool        ready_ = false;
};

/** The field an effect draws with, or null when it draws without one. */
ActionField* FieldForEffect(const std::string& effect_id);
void SetFieldOrigin01(const ClipOrigin01& origin);
void ResetFields();

} // namespace Action
