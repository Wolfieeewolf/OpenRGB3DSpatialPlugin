/*---------------------------------------------------------*\
| GpuReadbackRing.cpp                                       |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include "GpuReadbackRing.h"

#include <cstring>

bool GpuReadbackRing::Issue(QOpenGLExtraFunctions* gl, int w, int h, std::uint64_t key)
{
    if(!gl || w <= 0 || h <= 0)
    {
        return false;
    }

    const int bytes = w * h * 4;
    if(bytes != bytes_ || slots_[0].pbo == 0)
    {
        Release(gl);
        for(int i = 0; i < kSlots; i++)
        {
            gl->glGenBuffers(1, &slots_[i].pbo);
            if(slots_[i].pbo == 0)
            {
                Release(gl);
                return false;
            }
            gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, slots_[i].pbo);
            gl->glBufferData(GL_PIXEL_PACK_BUFFER, bytes, nullptr, GL_STREAM_READ);
        }
        gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        bytes_ = bytes;
        last_.assign((size_t)bytes, 0);
    }

    /*-----------------------------------------------------*\
    | Reuse the oldest slot. If its read never got taken    |
    | (the GPU is far behind) it is dropped: a newer one    |
    | is on its way.                                        |
    \*-----------------------------------------------------*/
    Slot& slot = slots_[next_];
    next_ = (next_ + 1) % kSlots;
    if(slot.fence)
    {
        gl->glDeleteSync(slot.fence);
        slot.fence = nullptr;
    }

    gl->glPixelStorei(GL_PACK_ALIGNMENT, 1);
    gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, slot.pbo);
    gl->glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    slot.fence   = gl->glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    slot.pending = (slot.fence != nullptr);
    slot.key     = key;
    slot.seq     = ++seq_;
    return slot.pending;
}

const unsigned char* GpuReadbackRing::Latest(QOpenGLExtraFunctions* gl, std::uint64_t key)
{
    if(!gl)
    {
        return nullptr;
    }

    /*-----------------------------------------------------*\
    | Newest finished slot for this key. A zero timeout     |
    | only asks the fence; the flush bit makes sure the     |
    | fence has been sent to the GPU at all.                |
    \*-----------------------------------------------------*/
    Slot* best = nullptr;
    for(int i = 0; i < kSlots; i++)
    {
        Slot& slot = slots_[i];
        if(!slot.pending || slot.key != key || (best && slot.seq < best->seq))
        {
            continue;
        }
        const GLenum status = gl->glClientWaitSync(slot.fence, GL_SYNC_FLUSH_COMMANDS_BIT, 0);
        if(status == GL_ALREADY_SIGNALED || status == GL_CONDITION_SATISFIED)
        {
            best = &slot;
        }
    }

    if(best)
    {
        gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, best->pbo);
        const void* ptr = gl->glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, bytes_, GL_MAP_READ_BIT);
        if(ptr)
        {
            std::memcpy(last_.data(), ptr, (size_t)bytes_);
            gl->glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
            last_key_ = key;
            has_last_ = true;
        }
        gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

        /*-------------------------------------------------*\
        | This read and every older one are used up.        |
        \*-------------------------------------------------*/
        const std::uint64_t used = best->seq;
        for(int i = 0; i < kSlots; i++)
        {
            if(slots_[i].pending && slots_[i].seq <= used)
            {
                gl->glDeleteSync(slots_[i].fence);
                slots_[i].fence   = nullptr;
                slots_[i].pending = false;
            }
        }
    }

    return (has_last_ && last_key_ == key) ? last_.data() : nullptr;
}

std::uint64_t GpuReadbackRing::PointsKey(const float* data, int floats, int w, int h, std::uint64_t salt)
{
    std::uint64_t k = 1469598103934665603ull ^ salt;
    k = (k ^ (std::uint64_t)(unsigned int)w) * 1099511628211ull;
    k = (k ^ (std::uint64_t)(unsigned int)h) * 1099511628211ull;
    k = (k ^ (std::uint64_t)(unsigned int)floats) * 1099511628211ull;
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(data);
    const size_t n = data ? (size_t)floats * sizeof(float) : 0;
    for(size_t i = 0; i < n; i++)
    {
        k = (k ^ bytes[i]) * 1099511628211ull;
    }
    return k;
}

void GpuReadbackRing::Release(QOpenGLExtraFunctions* gl)
{
    for(int i = 0; i < kSlots; i++)
    {
        if(gl)
        {
            if(slots_[i].fence)
            {
                gl->glDeleteSync(slots_[i].fence);
            }
            if(slots_[i].pbo)
            {
                gl->glDeleteBuffers(1, &slots_[i].pbo);
            }
        }
        slots_[i] = Slot();
    }
    next_     = 0;
    bytes_    = 0;
    has_last_ = false;
    last_key_ = 0;
}
