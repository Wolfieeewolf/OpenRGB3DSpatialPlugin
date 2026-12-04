// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "SpatialFieldAssistBase.h"
#include "SpatialVolumeFieldEngine.h"

#include <QImage>
#include <QVector3D>

/**
 * Thin per-effect owner for SpatialVolumeFieldEngine (see SpatialFieldAssistBase).
 * Kept (vs bare Engine) so fail-latch / lazy create stay out of every effect class.
 */
class SpatialVolumeFieldAssist : public SpatialFieldAssistBase<SpatialVolumeFieldEngine>
{
public:
    void setResolution(int n);

    /** Optional media for sampler2D u_media. Applied on next prepareProgram. */
    void setMediaTexture(const QImage& image, bool wrap);
    void clearMediaTexture();

    /** Compile + uniforms only (no dense atlas). LED / Action point-eval path. */
    bool prepareProgram(std::uint64_t render_sequence, float time_sec, const float* params, int param_count);

    bool ensureAtlasTextureReady();
    unsigned int atlasTextureId() const;
    int atlasTextureResolution() const;
    bool exportAtlasRgba8(std::vector<unsigned char>& out_rgba, int& out_n);

    /** volumeMain at each point (interleaved xyz -> interleaved rgb). */
    bool evaluateAtPoints(const float* xyz01, int count, float* out_rgb);

    /** Point eval with the display finish chained on the GPU (one pass pair, one read-back). */
    bool evaluateAtPointsFinished(const float* xyz01, int count, float* out_rgb,
                                  const SpatialVolumeFieldEngine::DisplayFinish& finish);

    /** See SpatialVolumeFieldEngine::setDeferredPointReadback. Off for the shared Action engines. */
    void setDeferredPointReadback(bool on) { deferred_point_readback_ = on; }

    /** Single-point volumeMain; prefer evaluateAtPoints for batches. */
    QVector3D sampleTrue01(float x, float y, float z);

private:
    void applyEngineSize(SpatialVolumeFieldEngine& engine) override;
    bool engineNeedsRefresh() const override;

    int resolution_ = 32;
    QImage pending_media_;
    bool pending_wrap_ = false;
    bool has_pending_media_ = false;
    bool deferred_point_readback_ = true;
};
