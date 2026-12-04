// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "SpatialOverlayHandoff.h"

#include <QImage>
#include <QString>
#include <QVector3D>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

class QOffscreenSurface;
class QOpenGLContext;
class QOpenGLFramebufferObject;
class QOpenGLShaderProgram;

/**
 * Volume field GPU: GLSL `volumeMain(out, p01)` with optional `u_media`.
 *
 * Production path: ensureProgramReady + evaluateAtPoints (exact sample UVs).
 * ensureReady / sample01 remain for callers that still request a dense bake.
 */
class SpatialVolumeFieldEngine
{
public:
    static constexpr int kMaxParams = 64;
    static constexpr int kMinResolution = 8;
    /** Dense overlay atlas edge. LEDs use point-eval (not this). 64³ ≈ 5.3× cost of 32³. */
    static constexpr int kMaxResolution = 64;
    static constexpr int kMaxMediaEdge = 1024;
    static constexpr int kMaxPointEdge = 2048;

    struct Params
    {
        float time_sec = 0.0f;
        float values[kMaxParams] = {};
        int count = 0;
    };

    SpatialVolumeFieldEngine();
    ~SpatialVolumeFieldEngine();

    SpatialVolumeFieldEngine(const SpatialVolumeFieldEngine&) = delete;
    SpatialVolumeFieldEngine& operator=(const SpatialVolumeFieldEngine&) = delete;

    void setFragmentBody(const QString& glsl_body);
    void setResolution(int n);
    void setParams(const Params& params);

    /** Optional 2D media for volumeMain (sampler2D u_media). Empty clears to 1x1 black. */
    void setMediaTexture(const QImage& image, bool wrap);
    void clearMediaTexture();
    bool mediaDirty() const;

    /**
     * Compile program + upload media/params (no atlas bake). Enough for evaluateAtPoints.
     * Returns false if GL unavailable or compile failed.
     */
    bool ensureProgramReady();

    /** Rebuild atlas if dirty (includes CPU readback for sample01). */
    bool ensureReady();

    /** Dense atlas FBO + overlay handoff (no CPU readback) for room-grid overlay. */
    bool ensureAtlasTextureReady();
    /** Durable handoff texture (share-group); never the transient bake-FBO id alone. */
    unsigned int atlasTextureId() const;
    int atlasTextureResolution() const;
    /**
     * Bake atlas if needed, then copy RGBA8 pixels out of the pool FBO.
     * out_rgba is width=n, height=n*n, tightly packed. Safe across Stop/idle re-bakes.
     */
    bool exportAtlasRgba8(std::vector<unsigned char>& out_rgba, int& out_n);

    /**
     * True effect: run volumeMain at each XYZ in [0,1]^3 (interleaved xyz, count points).
     * Writes interleaved RGB float [0,1] into out_rgb (count*3).
     * Uses PBO double-buffer readback when available (avoids GPU→CPU pipeline stalls).
     */
    bool evaluateAtPoints(const float* xyz01, int count, float* out_rgb);

    /** Deferred read-back returns the previous call's colours (one frame late, no GPU wait).
     *  Only correct when one caller evaluates the same points every frame: a shared engine
     *  called for several clips or devices per frame must turn it off, or one caller gets
     *  another's colours whenever their point counts match. */
    void setDeferredPointReadback(bool on) { deferred_point_readback_ = on; }

    /** Overlay-matching display finish (HSV/surface/hex/…). In-place on interleaved RGB. */
    struct DisplayFinish
    {
        int mode = 0; /* GpuRoomGridOverlayLayer::Finish */
        float hue_scroll_deg = 0.0f;
        bool rainbow = false;
        /** 0 = Flat/Basic (legacy), 1 = Rich/Masterpiece shading. */
        int material_rich = 1;
        float hue_shift_deg = 0.0f;
        float sat_mul = 1.0f;
        int palette_count = 0;
        float palette[8][3] = {};
    };
    bool applyDisplayFinish(float* rgb_inout, int count, const DisplayFinish& finish);

    /** Trilinear sample of atlas RGB (0..1). Safe if ensureReady failed (returns 0). */
    QVector3D sample01(float x, float y, float z) const;

    /** Scalar convenience: red channel. */
    float sampleScalar01(float x, float y, float z) const;

    bool isAvailable() const { return available_.load(); }
    QString lastError() const;

private:
    bool initGl();
    void shutdownGl();
    bool compilePrograms(const QString& body);
    bool ensureFinishProgram();
    bool ensureFbo(int n);
    bool ensurePointFbo(int w, int h);
    bool renderAtlas(bool readback_cpu);
    void readbackAtlas(int n);
    void destroyPbos();
    bool ensurePbos(int n);
    void destroyPointPbos();
    bool ensurePointPbos(int bytes);
    void destroyMediaTexture();
    bool uploadMediaTexture();
    void destroyPointsTexture();
    bool uploadPointsTexture(const float* xyz01, int count, int w, int h);
    void destroyRawRgbTexture();
    bool uploadRawRgbTexture(const float* rgb, int count, int w, int h);
    void unpackPointReadback(const unsigned char* rgba, int w, int h, int count, float* out_rgb);

    QString fragment_body_;
    Params params_{};
    int resolution_ = 32;

    mutable std::mutex mutex_;
    std::vector<float> atlas_rgb_;
    int atlas_res_ = 0;
    int atlas_gpu_n_ = 0;
    float atlas_gpu_time_sec_ = -1e9f;
    bool body_dirty_ = true;
    bool params_dirty_ = true;
    bool size_dirty_ = true;
    bool media_dirty_ = false;
    std::atomic<bool> available_{false};
    QString last_error_;

    QImage media_image_;
    bool media_wrap_ = false;
    qint64 media_cache_key_ = 0;
    unsigned int media_tex_id_ = 0;
    int media_tex_w_ = 0;
    int media_tex_h_ = 0;

    std::unique_ptr<QOpenGLShaderProgram> program_;
    std::unique_ptr<QOpenGLShaderProgram> point_program_;
    std::unique_ptr<QOpenGLShaderProgram> finish_program_;
    std::unique_ptr<QOpenGLFramebufferObject> fbo_;
    std::unique_ptr<QOpenGLFramebufferObject> point_fbo_;
    SpatialOverlayHandoff overlay_handoff_;
    int fbo_n_ = 0;
    int point_fbo_w_ = 0;
    int point_fbo_h_ = 0;
    unsigned int points_tex_id_ = 0;
    int points_tex_w_ = 0;
    int points_tex_h_ = 0;
    unsigned int raw_rgb_tex_id_ = 0;
    int raw_rgb_tex_w_ = 0;
    int raw_rgb_tex_h_ = 0;
    std::vector<float> raw_rgb_upload_;
    bool gl_ok_ = false;

    unsigned int pbos_[2] = {0, 0};
    int pbo_write_idx_ = 0;
    int pbo_bytes_ = 0;
    bool pbo_has_pending_ = false;
    int pbo_pending_n_ = 0;

    /** Separate PBOs for evaluateAtPoints (atlas PBOs are sized to n³). */
    unsigned int point_pbos_[2] = {0, 0};
    int point_pbo_write_idx_ = 0;
    int point_pbo_bytes_ = 0;
    bool point_pbo_has_pending_ = false;
    bool deferred_point_readback_ = true;
    int point_pbo_pending_w_ = 0;
    int point_pbo_pending_h_ = 0;
    int point_pbo_pending_count_ = 0;

    std::vector<unsigned char> readback_staging_;
    std::vector<float> points_upload_;
};
