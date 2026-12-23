// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "Action.h"
#include "gpu/EffectGpu.h"

#include <memory>
#include <mutex>
#include <string>

class GpuField;
class QString;

namespace Action
{

/**
 * One kind of GPU field a clip can show (toolbox shader, particles, ribbons, built-in):
 * a volumeMain body with its params, sampled at the LEDs. PrepareForClip, then Ask for all points
 * at once. No CPU fallback: without the GPU it stays dark.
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

    /** Ask for the field at each room-normalized XYZ (interleaved), RGBA8 for `output` to Take. The clip
     *  can be let go of right after. */
    bool Ask(const float* xyz01, int count, EffectGpu::Output& output);

protected:
    /** Set the shader when `body_id` changed, then its params. Call with mutex_ held. */
    bool Prepare(const std::string& body_id, const QString& body, float time_sec, const float* params, int count);
    /** The same for one of our own, a file in resources/shaders/effects. */
    bool Prepare(const char* file, float time_sec, const float* params, int count);
    /** What a toolbox shader gets as u_params. Gives its time, which runs on while a clip repeats. */
    static float ClipParams(const Clip& clip, int local_ms, float slowest, float (&params)[6]);
    /** From a room point to the point the shader sees. */
    virtual float MapAxis(float room01, float origin01) const;

    mutable std::mutex mutex_;
    ClipOrigin01       origin_;

private:
    std::unique_ptr<GpuField> field_;
    std::string loaded_id_;
};

/** The field an effect draws with, or null when it draws without one. */
ActionField* FieldForEffect(const std::string& effect_id);
void SetFieldOrigin01(const ClipOrigin01& origin);
void ResetFields();

} // namespace Action
