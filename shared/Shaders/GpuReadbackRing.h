/*---------------------------------------------------------*\
| GpuReadbackRing.h                                         |
|                                                           |
|   GPU -> CPU read-back that never waits on the GPU.       |
|   Each read goes into one of three pixel buffers with a   |
|   fence; a result is taken only once its fence says the   |
|   GPU has finished it. While a game keeps the GPU busy    |
|   the caller gets the newest finished result (a frame or  |
|   two old) instead of stalling the window thread.         |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#pragma once

#include <QOpenGLExtraFunctions>

#include <cstdint>
#include <vector>

class GpuReadbackRing
{
public:
    GpuReadbackRing() = default;
    GpuReadbackRing(const GpuReadbackRing&) = delete;
    GpuReadbackRing& operator=(const GpuReadbackRing&) = delete;

    /*-----------------------------------------------------*\
    | Pixels of the bound framebuffer (0,0,w,h RGBA8) for   |
    | `key` (what the pixels mean: size, points, shader).   |
    | Queues this frame's read and returns the newest one   |
    | the GPU has finished. Waits for the GPU only when     |
    | there is none yet for the key (first frame, change)   |
    | or when `wait` asks for this very frame. Context must |
    | be current; the pointer is good until the next call.  |
    \*-----------------------------------------------------*/
    const unsigned char* Read(QOpenGLExtraFunctions* gl, int w, int h, std::uint64_t key, bool wait);

    /*-----------------------------------------------------*\
    | Free the buffers and fences (context current), or     |
    | with gl == nullptr only forget them (context lost).   |
    \*-----------------------------------------------------*/
    void Release(QOpenGLExtraFunctions* gl);

    /*-----------------------------------------------------*\
    | Key for a read of `count` samples taken at `data`     |
    | (`floats` values): two calls only share a key when    |
    | they asked about the same points, so a result is      |
    | never handed to a different point set.                |
    \*-----------------------------------------------------*/
    static std::uint64_t PointsKey(const float* data, int floats, int w, int h, std::uint64_t salt);

private:
    static constexpr int kSlots = 3;

    struct Slot
    {
        GLuint          pbo     = 0;
        const void*     mapped  = nullptr;  /* always mapped (OpenGL 4.4), else mapped per read */
        GLsync          fence   = nullptr;
        bool            pending = false;
        std::uint64_t   key     = 0;
        std::uint64_t   seq     = 0;
    };

    /** Make a slot's buffer. False if the driver gave none. */
    static bool Create(QOpenGLExtraFunctions* gl, Slot& slot, int bytes);
    /** Queue a read into the oldest buffer. False if the buffers could not be made. */
    bool Issue(QOpenGLExtraFunctions* gl, int w, int h, std::uint64_t key);
    /** Newest finished read for `key`, without waiting; null while there is none. */
    const unsigned char* Latest(QOpenGLExtraFunctions* gl, std::uint64_t key);
    /** Drop the reads still in flight. */
    void ForgetPending(QOpenGLExtraFunctions* gl);

    Slot                        slots_[kSlots];
    int                         next_       = 0;
    int                         bytes_      = 0;
    std::uint64_t               seq_        = 0;
    std::vector<unsigned char>  last_;
    std::uint64_t               last_key_   = 0;
    bool                        has_last_   = false;
};
