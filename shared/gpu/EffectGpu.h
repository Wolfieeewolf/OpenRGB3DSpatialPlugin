// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTGPU_H
#define EFFECTGPU_H

#include <QByteArray>
#include <QSize>
#include <QString>

#include <cstdint>
#include <memory>
#include <vector>

/**
 * The effects' shaders, drawn off-screen on a thread of their own.
 *
 * A shader answers "what colour is at these points?". What a frame asks for is drawn together and
 * read back once; only that thread waits for the graphics card, and the window thread takes the
 * newest colours that are ready. Shaders compile on other threads, so nothing freezes meanwhile.
 * Works whether or not the 3D view has ever been shown. Call it from the window thread.
 */
namespace EffectGpu
{
/** Effects can use the GPU while one of these exists (the plugin tab owns it). */
class Lifetime
{
public:
    Lifetime();
    ~Lifetime();
    Lifetime(const Lifetime&) = delete;
    Lifetime& operator=(const Lifetime&) = delete;
};

/** Around one frame: everything asked for inside goes to the GPU together at the end. */
class FrameScope
{
public:
    FrameScope();
    ~FrameScope();
    FrameScope(const FrameScope&) = delete;
    FrameScope& operator=(const FrameScope&) = delete;
};

enum class State
{
    Compiling,
    Ready,
    Failed
};

/** Whether something stayed dark since the last call because its shader was still compiling, or the
 *  graphics device was gone: a still picture wants to be drawn again soon. Asking clears it. */
bool TakeSkipped();

/** Points and list entries are laid out in rows of this many texels (kRow in points.glsl). */
constexpr int kRow = 1024;

/** A fragment shader, or a stage's vertex shader. The same text always gives the same object. */
class Shader;
/** `source` as for GpuSupport::Bake; its uniform block starts with "ivec4 u_run" (see points.glsl).
 *  `label` names it in the log. Nothing is compiled before it is first needed. */
std::shared_ptr<Shader> MakeShader(const QByteArray& source, const QString& label, bool vertex = false);
/** Starts the compile when needed. */
State StateOf(const std::shared_ptr<Shader>& shader);
QString ErrorOf(const std::shared_ptr<Shader>& shader);
/** A file from resources/shaders/effects. */
QByteArray ShaderFile(const char* name);

/** A picture or a list of numbers for a shader to read. Not changed once made: one that is asked
 *  for again is not uploaded again. */
struct Input
{
    int        width  = 0;
    int        height = 0;
    bool       floats = false; /* four floats per texel, else four bytes */
    bool       smooth = false;
    bool       repeat = false;
    QByteArray pixels;
};
typedef std::shared_ptr<const Input> InputRef;

/** `texels` list entries (four floats each), padded to whole rows. */
std::shared_ptr<Input> MakeList(int texels);

/** A picture a job draws for itself before its colours, four floats per texel. */
struct Stage
{
    std::shared_ptr<Shader> shader;
    QSize                   size;
    /** Whole floats, read texel by texel; otherwise half ones, read smoothly. */
    bool                    exact = false;
    /** Null: the shader runs for the whole picture. Else this vertex shader places `count` rectangles
     *  (INSTANCE_ID, and VERTEX_ID 0 to 5 for two triangles), whose colours add up. u_run.z is 1 when
     *  rows count upwards in gl_Position.y, else -1. */
    std::shared_ptr<Shader> corners;
    int                     count = 0;
};

struct Job
{
    std::shared_ptr<Shader> shader;
    QByteArray              values;    /* the uniform block after u_run, std140 */
    std::vector<InputRef>   inputs;    /* TEXTURE(1) and up; null: one black texel */
    int                     count = 0; /* how many points, or */
    QSize                   picture;   /* a whole picture */
    /** Drawn first, in this order, with the same values and inputs. Each finds the ones before it after the
     *  inputs, and `shader` finds them all there. */
    std::vector<Stage>      stages;
    /** Points only, or null: drawn over this one, at the same points; its colours are the ones that
     *  arrive. It finds what this one drew, texel for texel, as its input number `below`. */
    std::shared_ptr<const Job> over;
    int                     below = 0;
};

/** Where one caller's colours arrive. */
class Output
{
public:
    Output();
    ~Output();
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;

    /** Ask for `job` and get RGBA8 colours: one per point, or the picture row by row with
     *  gl_FragCoord.y = 0.5 first. `key` says what is asked for. Without `wait` these are the newest
     *  finished ones for the key, normally from the last frame; the first time, or with `wait`,
     *  this very job is waited for. Empty while a shader compiles and when the GPU is no use. */
    QByteArray Draw(const Job& job, std::uint64_t key, bool wait);

    /** The same, waited for, in two steps: ask with as many outputs as there are things to draw, and
     *  take the colours after that. All of it is then one trip. False when there is nothing to take. */
    bool Ask(const Job& job, std::uint64_t key);
    QByteArray Take();

    struct Slot;

private:
    std::shared_ptr<Slot> slot_;
};
}

#endif
