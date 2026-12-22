// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionField.h"
#include "ActionBuiltinGpu.h"
#include "ActionParticleField.h"
#include "ActionRibbonField.h"
#include "ActionVolumeField.h"
#include "SpatialVolumeFieldAssist.h"

#include <algorithm>
#include <vector>

namespace Action
{

float FieldRgb::Peak() const
{
    return std::max(r, std::max(g, b));
}

ActionField::ActionField() = default;
ActionField::~ActionField() = default;

void ActionField::Reset()
{
    std::lock_guard<std::mutex> lock(mutex_);
    assist_.reset();
    loaded_id_.clear();
    ready_ = false;
    origin_ = ClipOrigin01();
}

void ActionField::SetOrigin01(const ClipOrigin01& origin)
{
    std::lock_guard<std::mutex> lock(mutex_);
    origin_.ox = std::clamp(origin.ox, 0.0f, 1.0f);
    origin_.oy = std::clamp(origin.oy, 0.0f, 1.0f);
    origin_.oz = std::clamp(origin.oz, 0.0f, 1.0f);
    origin_.size = std::clamp(origin.size, 0.05f, 2.0f);
}

bool ActionField::IsAvailable() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return ready_ && assist_->isAvailable();
}

bool ActionField::Prepare(const std::string& body_id, const QString& body,
                          float time_sec, const float* params, int count)
{
    ready_ = false;
    if(body.trimmed().isEmpty())
    {
        loaded_id_.clear();
        return false;
    }
    if(!assist_)
    {
        assist_ = std::make_unique<SpatialVolumeFieldAssist>();
        /* One engine serves every clip and lane: never hand back another call's colours. */
        assist_->setDeferredPointReadback(false);
    }
    if(loaded_id_ != body_id)
    {
        assist_->setFragmentBody(body);
        loaded_id_ = body_id;
    }
    ready_ = assist_->prepare(time_sec, params, count);
    return ready_;
}

float ActionField::MapAxis(float room01, float) const
{
    return room01;
}

bool ActionField::EvaluateAtPoints(const float* xyz01, int count, float* out_rgb)
{
    if(!xyz01 || !out_rgb || count <= 0)
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if(!ready_ || !assist_->isAvailable())
    {
        return false;
    }
    const float origin[3] = {origin_.ox, origin_.oy, origin_.oz};
    std::vector<float> points((size_t)count * 3u);
    for(size_t i = 0; i < points.size(); ++i)
    {
        points[i] = std::clamp(MapAxis(xyz01[i], origin[i % 3u]), 0.0f, 1.0f);
    }
    return assist_->evaluateAtPoints(points.data(), count, out_rgb);
}

FieldRgb ActionField::Sample01(float nx, float ny, float nz)
{
    const float xyz[3] = {nx, ny, nz};
    float rgb[3] = {};
    if(!EvaluateAtPoints(xyz, 1, rgb))
    {
        return FieldRgb();
    }
    return FieldRgb{rgb[0], rgb[1], rgb[2]};
}

/* In order of preference: a built-in body only counts when the effect brings no field of its own. */
static ActionField* const* AllFields()
{
    static ActionField* const fields[] = {&VolumeField(), &ParticleField(), &RibbonField(), &BuiltinField(), nullptr};
    return fields;
}

ActionField* FieldForEffect(const std::string& effect_id)
{
    for(ActionField* const* field = AllFields(); *field; ++field)
    {
        if((*field)->Uses(effect_id))
        {
            return *field;
        }
    }
    return nullptr;
}

void SetFieldOrigin01(const ClipOrigin01& origin)
{
    for(ActionField* const* field = AllFields(); *field; ++field)
    {
        (*field)->SetOrigin01(origin);
    }
}

void ResetFields()
{
    for(ActionField* const* field = AllFields(); *field; ++field)
    {
        (*field)->Reset();
    }
}

} // namespace Action
