// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GPUFIELD_H
#define GPUFIELD_H

#include "EffectGpu.h"
#include "LEDPosition3D.h"

#include <QImage>
#include <array>

/**
 * One author's shader with its settings, for the whole effect engines family:
 * - Volume: volumeMain(out vec4, in vec3 p01), colours anywhere in a box;
 * - Screen: spatialMain(out vec4, in vec2 frag_coord), a flat picture.
 * A body can also have particleMain(int i, out vec4 a, out vec4 b, out vec4 c, out vec4 d): worked out once a
 * frame for up to 64 things that move, for the main function to read back with particle(i, 0..3).
 * A Volume can have thousands (SetParticles): they are drawn into a volume of light, which the main function reads
 * at one place with particlesAt(p01), and particlesLight(p01) for what arrives there from all over the room.
 * Each frame: Prepare once, then ask for colours. Without the GPU everything stays dark.
 */
class GpuField
{
public:
    enum class Kind
    {
        Volume,
        Screen
    };
    static constexpr int kMaxParams     = 64;
    static constexpr int kMaxVolumeEdge = 64;
    static constexpr int kMaxMediaEdge  = 1024;
    static constexpr int kFewParticles  = 64;
    static constexpr int kMaxParticles  = 16384;
    static constexpr int kMaxLights     = 32;
    static constexpr int kMaxPresses    = 32;
    static constexpr int kMaxScreens     = 4;
    static constexpr int kScreenEdge     = 256; /* a screen's picture is no longer than this */
    static constexpr int kScreenSoftEdge = 64;

    explicit GpuField(Kind kind) : kind_(kind) {}

    /** From a point in the room to 0..1 in the field's box: rows of a matrix. */
    struct Place
    {
        float rows[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    };
    /** Volume: this many glowing particles (see swarm.glsl), instead of a few to read one by one. Before SetBody. */
    void SetParticles(int count);
    /** How long the box is each way, for light and round things in it. */
    void SetProportions(float x, float y, float z);
    /** Volume: RoomLayout::Mode, how the look is laid out in the box. */
    void SetRoomLayout(int mode) { room_layout_ = mode; }
    /** Volume: where lights are, 0..1 in the box, and the room's corners there. `fill_room`: the look fills all of
     *  the room, not just the box round its lights. After SetProportions. */
    void SetLights(const std::vector<Vector3D>& places, const Vector3D& room_low, const Vector3D& room_high, bool fill_room);
    /** One key or button: what u_presses in field.glsl holds. */
    struct Press
    {
        float place[4];
        float more[4];
    };
    /** Volume: newest first; how much is going on, 0..1; the newest one's number, without jumps. */
    void SetPresses(const std::vector<Press>& presses, float busy, float turn);
    /** One screen: what u_screens in field.glsl holds. */
    struct Screen
    {
        Place place;            /* from the box to metres from its middle: to its right, up, and out of it */
        float half[2] = {1.0f, 1.0f};
        float reach = 1.0f;
        float brightness = 1.0f;
        float pixels[4] = {};   /* how big its picture in the media is, and its small one */
        float wave[4] = {};     /* seconds: how long its picture takes to the farthest place, between two
                                   pictures of the past, and since the newest of those */
    };
    /** Volume: their pictures are the media. */
    void SetScreens(const std::vector<Screen>& screens);
    /** `label` names the shader in the log. */
    void SetBody(const QString& body, const QString& label);
    /** Volume: cells along one edge of the room grid's box. */
    void SetEdge(int cells);
    /** Screen: the picture's size. */
    void SetSize(const QSize& size);
    /** Volume: the picture behind u_media; a null image is black. */
    void SetMedia(const QImage& image, bool repeat);

    /** This frame's time and params. False while the shader compiles, or when it can't be used. */
    bool Prepare(float time_sec, const float* params, int count);
    /** What the last Prepare said: doesn't change halfway through a frame. */
    bool IsReady() const { return ready_; }
    QString Error() const;

    /** Running the shader at points in the room: a job whose first input is their list. Screen:
     *  `projection` says how the flat picture lies in the box (project.glsl). Null while there is no
     *  shader. */
    std::shared_ptr<EffectGpu::Job> AtPoints(const Place& place, int projection = -1) const;
    /** This very moment's colours at `count` points (Volume: x,y,z each, Screen: u,v), 0..1, for `output`
     *  to Take: RGBA8. For a field that serves several clips in one frame. */
    bool Ask(const float* points, int count, EffectGpu::Output& output) const;
    /** Volume: every cell, slices one above the other. Screen: the whole picture, bottom row first.
     *  RGBA8; empty when there is none. */
    QByteArray Picture(bool exact);
    QSize PictureSize() const { return size_; }

private:
    EffectGpu::Job MakeJob() const;
    EffectGpu::InputRef MakePoints(const float* points, int count) const;

    const Kind                         kind_;
    std::shared_ptr<EffectGpu::Shader> shader_;
    int                                swarm_ = 0;  /* SetParticles; 0: none */
    int                                room_layout_ = 0;
    float                              proportions_[3] = {1.0f, 1.0f, 1.0f};
    /* field.glsl: u_lights, u_lights_low, u_lights_high */
    float                              lights_[kMaxLights + 2][4] = {};
    /* field.glsl: u_press_info, u_presses */
    float                              press_info_[4] = {};
    std::array<Press, kMaxPresses>     presses_{};
    /* field.glsl: u_screen_count, u_screens */
    int                                screen_count_ = 0;
    std::array<Screen, kMaxScreens>    screens_{};
    std::vector<EffectGpu::Stage>      stages_;     /* particleMain and what follows from it; mostly empty */
    std::uint64_t                      revision_ = 0; /* part of every key: no old shader's colours */
    bool                               ready_    = false;
    QSize                              size_{32, 32 * 32};
    QByteArray                         values_;
    EffectGpu::InputRef                media_;
    qint64                             media_key_    = 0;
    bool                               media_repeat_ = false;
    EffectGpu::Output                  picture_;
};

#endif
