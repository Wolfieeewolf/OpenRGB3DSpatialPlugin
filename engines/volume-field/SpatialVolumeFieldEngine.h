// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "GpuReadbackRing.h"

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
 * LEDs: ensureReady + evaluateAtPoints (exact sample UVs). Room-grid overlay: readAtlas.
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

    /** Compile the programs and upload the media. False if there is no GL or the compile failed. */
    bool ensureReady();

    /**
     * Bake the dense atlas for the room-grid overlay and copy out its pixels: RGBA8, width n,
     * height n*n, tightly packed. With `wait` they are this call's pixels; without, the newest
     * the GPU has finished (a frame or two old, no stall).
     */
    bool readAtlas(std::vector<unsigned char>& out_rgba, int& out_n, bool wait);

    /**
     * True effect: run volumeMain at each XYZ in [0,1]^3 (interleaved xyz, count points).
     * Writes interleaved RGB float [0,1] into out_rgb (count*3).
     */
    bool evaluateAtPoints(const float* xyz01, int count, float* out_rgb);

    struct DisplayFinish;
    /** As above, with the display finish applied on the GPU straight after (no CPU round trip,
     *  one never-wait read of the finished colours). finish == nullptr or mode 0: raw colours. */
    bool evaluateAtPoints(const float* xyz01, int count, float* out_rgb, const DisplayFinish* finish);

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

    bool isAvailable() const { return available_.load(); }
    QString lastError() const;

private:
    void shutdownGl();
    /** Programs compiled and media uploaded (pool context current). */
    bool prepareGpu();
    bool compilePrograms(const QString& body);
    bool ensureFinishProgram();
    bool ensureFbo(int n);
    bool ensurePointFbo(int w, int h);
    void destroyMediaTexture();
    bool uploadMediaTexture();
    void destroyPointsTexture();
    bool uploadPointsTexture(const float* xyz01, int count, int w, int h);
    void unpackPointReadback(const unsigned char* rgba, int w, int count, float* out_rgb) const;

    QString fragment_body_;
    Params params_{};
    int resolution_ = 32;

    mutable std::mutex mutex_;
    bool body_dirty_ = true;
    std::uint64_t body_revision_ = 0; /* part of the atlas read key: no old shader's pixels */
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
    std::unique_ptr<QOpenGLFramebufferObject> finish_fbo_; /* finish chained after point eval */
    std::unique_ptr<QOpenGLFramebufferObject> fbo_;
    std::unique_ptr<QOpenGLFramebufferObject> point_fbo_;
    int fbo_n_ = 0;
    int point_fbo_w_ = 0;
    int point_fbo_h_ = 0;
    unsigned int points_tex_id_ = 0;
    int points_tex_w_ = 0;
    int points_tex_h_ = 0;

    GpuReadbackRing point_readback_;
    GpuReadbackRing atlas_readback_;
    bool deferred_point_readback_ = true;

    std::vector<float> points_upload_;
};
