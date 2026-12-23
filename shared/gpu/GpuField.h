// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GPUFIELD_H
#define GPUFIELD_H

#include "EffectGpu.h"

#include <QImage>

/** Turns what a volume shader gives into the colour an LED shows (finish.frag). Laid out like its
 *  uniform block. */
struct GpuFinish
{
    int   mode          = 0; /* GpuRoomGridOverlayLayer::Finish; 0: colours as they are */
    int   rainbow       = 0;
    int   palette_count = 0;
    int   material_rich = 1; /* 0 = Flat/Basic, 1 = Rich/Masterpiece */
    float hue_scroll_deg = 0.0f;
    float hue_shift_deg  = 0.0f;
    float sat_mul        = 1.0f;
    float unused         = 0.0f;
    float palette[8][4]  = {};
};

/**
 * One author's shader with its settings, for the whole effect engines family:
 * - Volume: volumeMain(out vec4, in vec3 p01), colours anywhere in a box;
 * - Screen: spatialMain(out vec4, in vec2 frag_coord), a flat picture;
 * - Strip: stripMain(out vec4, in float s01), values along a line.
 * A body can also have particleMain(int i, out vec4 a, out vec4 b, out vec4 c, out vec4 d): worked out once a
 * frame for up to 64 things that move, for the main function to read back with particle(i, 0..3).
 * Each frame: Prepare once, then ask for colours. Without the GPU everything stays dark.
 */
class GpuField
{
public:
    enum class Kind
    {
        Volume,
        Screen,
        Strip
    };
    static constexpr int kMaxParams     = 64;
    static constexpr int kMaxVolumeEdge = 64;
    static constexpr int kMaxMediaEdge  = 1024;
    static constexpr int kMaxParticles  = 64; /* particles.glsl */

    explicit GpuField(Kind kind) : kind_(kind) {}

    /** `label` names the shader in the log. */
    void SetBody(const QString& body, const QString& label);
    /** Volume: cells along one edge of the room grid's box. */
    void SetEdge(int cells);
    /** Screen: the picture's size. Strip: how many steps, and 1. */
    void SetSize(const QSize& size);
    /** Volume: the picture behind u_media; a null image is black. */
    void SetMedia(const QImage& image, bool repeat);

    /** This frame's time and params. False while the shader compiles, or when it can't be used. */
    bool Prepare(float time_sec, const float* params, int count);
    /** What the last Prepare said: doesn't change halfway through a frame. */
    bool IsReady() const { return ready_; }
    QString Error() const;

    /** Colours at `count` points (Volume: x,y,z each, Screen: u,v), 0..1, as interleaved RGB.
     *  Normally those of the frame before. With `exact` this very frame's: needed when one field
     *  serves several clips. */
    bool Sample(const float* points, int count, float* out_rgb, const GpuFinish* finish = nullptr, bool exact = false);
    /** Volume: every cell, slices one above the other. Screen: the whole picture, bottom row first.
     *  RGBA8; empty when there is none. */
    QByteArray Picture(bool exact);
    QSize PictureSize() const { return size_; }
    /** Strip: the values (red) along the line. */
    bool Values(std::vector<float>* out, bool exact);

private:
    /** One set of points. A frame can ask for several: room and canvas LEDs. */
    struct PointSet
    {
        std::uint64_t       key  = 0;
        std::uint64_t       used = 0;
        EffectGpu::InputRef list;
        EffectGpu::Output   output;
    };

    EffectGpu::Job MakeJob() const;
    PointSet& PointsFor(const float* points, int count);

    const Kind                         kind_;
    std::shared_ptr<EffectGpu::Shader> shader_;
    std::shared_ptr<EffectGpu::Shader> table_shader_; /* particleMain; mostly null */
    std::uint64_t                      revision_ = 0; /* part of every key: no old shader's colours */
    bool                               ready_    = false;
    QSize                              size_{32, 32 * 32};
    QByteArray                         values_;
    EffectGpu::InputRef                media_;
    qint64                             media_key_    = 0;
    bool                               media_repeat_ = false;
    std::vector<std::unique_ptr<PointSet>> points_;
    std::uint64_t                      uses_ = 0;
    EffectGpu::Output                  picture_;
};

#endif
