// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "GpuReadbackRing.h"
#include "SpatialShaderUniforms.h"

#include <QObject>
#include <QString>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

class QOpenGLFramebufferObject;
class QOpenGLShaderProgram;

/**
 * 2D spatialMain renderer on the shared offscreen GL pool.
 * No extra GL context or worker thread — those crash Windows drivers when
 * combined with the viewport.
 *
 * LED colours: evaluate spatialMain at exact UVs (point FBO + small readback).
 * Room-grid overlay: the whole frame, via readFrame.
 */
class SpatialShaderEngine : public QObject
{
    Q_OBJECT
public:
    static constexpr int kMinEdge = 32;
    static constexpr int kMaxEdge = 1024;
    static constexpr int kMaxPointEdge = 2048;

    explicit SpatialShaderEngine(QObject* parent = nullptr);
    ~SpatialShaderEngine() override;

    void start();
    void stop();
    bool isRunning() const { return running_.load(); }

    void setRenderSize(int width, int height);
    void setFragmentBody(const QString& glsl_body);
    void setUniforms(const SpatialShaderUniforms& uniforms);

    /** Compile programs (and keep them warm). Call from the effect render thread. */
    bool ensureReady();

    /**
     * Evaluate spatialMain at UV01 pairs (interleaved u,v). Writes RGB 0..1 into out_rgb
     * (count * 3). Fail closed if GL/compile fails.
     */
    bool sampleAtUvs(const float* uv01, int count, float* out_rgb);

    /**
     * Draw the whole frame for the room-grid overlay and copy out its pixels: RGBA8, top row
     * first. With `wait` they are this call's pixels; without, the newest the GPU has finished
     * (a frame or two old, no stall).
     */
    bool readFrame(std::vector<unsigned char>& out_rgba, int& out_w, int& out_h, bool wait);

    QString lastError() const;

signals:
    void compileMessage(const QString& message);

private:
    bool compilePrograms(const QString& body);
    bool ensurePrograms();
    void destroyPointResources();
    bool ensurePointFbo(int w, int h);
    bool uploadUvTexture(const float* uv01, int count, int w, int h);
    void unpackPointReadback(const unsigned char* rgba, int w, int count, float* out_rgb) const;

    QString fragment_body_;
    SpatialShaderUniforms uniform_values_;
    int render_width_ = 1024;
    int render_height_ = 576;

    mutable std::mutex mutex_;
    std::atomic<bool> running_{false};
    bool body_dirty_ = true;
    std::uint64_t body_revision_ = 0; /* part of the frame read key: no old shader's pixels */
    QString last_error_;

    std::unique_ptr<QOpenGLShaderProgram> program_;
    std::unique_ptr<QOpenGLShaderProgram> point_program_;
    std::unique_ptr<QOpenGLFramebufferObject> fbo_;
    std::unique_ptr<QOpenGLFramebufferObject> point_fbo_;
    int fbo_w_ = 0;
    int fbo_h_ = 0;
    int point_fbo_w_ = 0;
    int point_fbo_h_ = 0;
    unsigned int uv_tex_id_ = 0;
    int uv_tex_w_ = 0;
    int uv_tex_h_ = 0;
    std::vector<float> uv_upload_;

    GpuReadbackRing point_readback_;
    GpuReadbackRing frame_readback_;
};
