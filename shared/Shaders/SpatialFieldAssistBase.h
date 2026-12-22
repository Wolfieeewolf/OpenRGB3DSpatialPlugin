// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QString>
#include <algorithm>
#include <memory>

#include "PluginLog.h"
#include "SpatialOffscreenGlPool.h"

/**
 * Shared per-effect owner for an offscreen field engine (volume or strip):
 * lazy engine creation and a permanent latch once its shader fails.
 * Effects call prepare exactly once per frame from PrepareGpuFields, then only
 * sample through the derived class. Derived classes add the size setter and
 * the sample accessors specific to their engine.
 */
template<typename EngineT>
class SpatialFieldAssistBase
{
public:
    void setFragmentBody(const QString& glsl_body)
    {
        const bool same = body_set_ && body_ == glsl_body;
        if(same && !unavailable_)
        {
            return;
        }
        body_ = glsl_body;
        body_set_ = true;
        // A new body gets a fresh try after a failed compile.
        unavailable_ = false;
        if(engine_)
        {
            engine_->setFragmentBody(body_);
        }
    }

    QString lastError() const
    {
        return engine_ ? engine_->lastError() : QString();
    }

    /** Hand the engine this frame's time and params, and get it ready to be sampled. */
    bool prepare(float time_sec, const float* params, int param_count)
    {
        if(unavailable_ || !body_set_ || body_.trimmed().isEmpty() || !SpatialOffscreenGlPool::warmUp())
        {
            return false;
        }
        if(!engine_)
        {
            engine_ = std::make_unique<EngineT>();
            engine_->setFragmentBody(body_);
            applyEngineSize(*engine_);
        }

        typename EngineT::Params p;
        p.time_sec = time_sec;
        p.count = std::clamp(param_count, 0, EngineT::kMaxParams);
        std::copy(params, params + p.count, p.values);
        engine_->setParams(p);
        if(engine_->ensureReady())
        {
            return true;
        }

        const QString err = engine_->lastError();
        if(err.contains(QStringLiteral("makeCurrent")))
        {
            return false; /* passing trouble: try again next frame */
        }
        LOG_WARNING("[OpenRGB3DSpatialPlugin] Field assist unavailable: %s",
                    err.isEmpty() ? "ensureReady failed" : err.toUtf8().constData());
        unavailable_ = true;
        return false;
    }

    bool isAvailable() const
    {
        return !unavailable_ && engine_ && engine_->isAvailable();
    }

protected:
    ~SpatialFieldAssistBase() = default;

    /** Push the derived size (resolution / width) onto a newly created engine. */
    virtual void applyEngineSize(EngineT& engine) = 0;

    std::unique_ptr<EngineT> engine_;

private:
    bool unavailable_ = false;
    QString body_;
    bool body_set_ = false;
};
