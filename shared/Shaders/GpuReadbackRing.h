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
    | Queue a read of the bound framebuffer (0,0,w,h RGBA8) |
    | for `key` (what the pixels mean: size, point count).  |
    | Context must be current. False if buffers failed.     |
    \*-----------------------------------------------------*/
    bool Issue(QOpenGLExtraFunctions* gl, int w, int h, std::uint64_t key);

    /*-----------------------------------------------------*\
    | Newest finished read for `key`, without waiting.      |
    | Null until one has finished for this key: the caller  |
    | then reads synchronously (first frame, size change).  |
    \*-----------------------------------------------------*/
    const unsigned char* Latest(QOpenGLExtraFunctions* gl, std::uint64_t key);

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
        GLsync          fence   = nullptr;
        bool            pending = false;
        std::uint64_t   key     = 0;
        std::uint64_t   seq     = 0;
    };

    Slot                        slots_[kSlots];
    int                         next_       = 0;
    int                         bytes_      = 0;
    std::uint64_t               seq_        = 0;
    std::vector<unsigned char>  last_;
    std::uint64_t               last_key_   = 0;
    bool                        has_last_   = false;
};
