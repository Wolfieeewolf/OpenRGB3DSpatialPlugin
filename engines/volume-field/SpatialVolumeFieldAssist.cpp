// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialVolumeFieldAssist.h"

#include <algorithm>

void SpatialVolumeFieldAssist::setResolution(int n)
{
    resolution_ = std::clamp(n, SpatialVolumeFieldEngine::kMinResolution, SpatialVolumeFieldEngine::kMaxResolution);
    if(engine_)
    {
        engine_->setResolution(resolution_);
    }
}

void SpatialVolumeFieldAssist::setMediaTexture(const QImage& image, bool wrap)
{
    pending_media_ = image;
    pending_wrap_ = wrap;
    has_pending_media_ = true;
    if(engine_)
    {
        engine_->setMediaTexture(pending_media_, pending_wrap_);
    }
}

void SpatialVolumeFieldAssist::clearMediaTexture()
{
    pending_media_ = QImage();
    pending_wrap_ = false;
    has_pending_media_ = true;
    if(engine_)
    {
        engine_->clearMediaTexture();
    }
}

void SpatialVolumeFieldAssist::applyEngineSize(SpatialVolumeFieldEngine& engine)
{
    engine.setResolution(resolution_);
    if(has_pending_media_)
    {
        engine.setMediaTexture(pending_media_, pending_wrap_);
    }
}

bool SpatialVolumeFieldAssist::readAtlas(std::vector<unsigned char>& out_rgba, int& out_n, bool wait)
{
    return engine_ && engine_->readAtlas(out_rgba, out_n, wait);
}

bool SpatialVolumeFieldAssist::evaluateAtPoints(const float* xyz01, int count, float* out_rgb)
{
    if(!engine_ || !xyz01 || !out_rgb || count <= 0)
    {
        return false;
    }
    engine_->setDeferredPointReadback(deferred_point_readback_);
    return engine_->evaluateAtPoints(xyz01, count, out_rgb);
}

bool SpatialVolumeFieldAssist::evaluateAtPointsFinished(const float* xyz01, int count, float* out_rgb,
                                                        const SpatialVolumeFieldEngine::DisplayFinish& finish)
{
    if(!engine_ || !xyz01 || !out_rgb || count <= 0)
    {
        return false;
    }
    engine_->setDeferredPointReadback(deferred_point_readback_);
    return engine_->evaluateAtPoints(xyz01, count, out_rgb, &finish);
}

QVector3D SpatialVolumeFieldAssist::sampleTrue01(float x, float y, float z)
{
    float xyz[3] = {
        std::clamp(x, 0.0f, 1.0f),
        std::clamp(y, 0.0f, 1.0f),
        std::clamp(z, 0.0f, 1.0f)
    };
    float rgb[3] = {};
    if(!evaluateAtPoints(xyz, 1, rgb))
    {
        return QVector3D(0.0f, 0.0f, 0.0f);
    }
    return QVector3D(rgb[0], rgb[1], rgb[2]);
}
