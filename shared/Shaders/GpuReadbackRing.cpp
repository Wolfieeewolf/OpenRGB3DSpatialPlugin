/*---------------------------------------------------------*\
| GpuReadbackRing.cpp                                       |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include "GpuReadbackRing.h"

#include <QOpenGLContext>

#include <cstring>

/*---------------------------------------------------------*\
| From OpenGL 4.4; Qt's OpenGL 4.1 headers may lack them.   |
\*---------------------------------------------------------*/
static constexpr GLbitfield kMapPersistent = 0x0040;
static constexpr GLbitfield kMapCoherent   = 0x0080;
static constexpr GLbitfield kClientStorage = 0x0200;
typedef void (QOPENGLF_APIENTRYP BufferStorageFn)(GLenum target, GLsizeiptr size, const void* data, GLbitfield flags);

bool GpuReadbackRing::Create(QOpenGLExtraFunctions* gl, Slot& slot, int bytes)
{
    gl->glGenBuffers(1, &slot.pbo);
    if(slot.pbo == 0)
    {
        return false;
    }
    gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, slot.pbo);

    /*-----------------------------------------------------*\
    | A buffer that stays mapped lives in main memory, so   |
    | the GPU copies the pixels over by itself. Mapping it  |
    | for each read made the caller wait for that copy (4   |
    | ms for an overlay picture). macOS stops at OpenGL 4.1 |
    | and keeps mapping per read.                           |
    \*-----------------------------------------------------*/
    QOpenGLContext* context = QOpenGLContext::currentContext();
    BufferStorageFn buffer_storage = nullptr;
    if(context && context->hasExtension(QByteArrayLiteral("GL_ARB_buffer_storage")))
    {
        buffer_storage = reinterpret_cast<BufferStorageFn>(context->getProcAddress("glBufferStorage"));
    }
    if(buffer_storage)
    {
        const GLbitfield access = GL_MAP_READ_BIT | kMapPersistent | kMapCoherent;
        buffer_storage(GL_PIXEL_PACK_BUFFER, bytes, nullptr, access | kClientStorage);
        slot.mapped = gl->glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, bytes, access);
    }
    else
    {
        gl->glBufferData(GL_PIXEL_PACK_BUFFER, bytes, nullptr, GL_STREAM_READ);
    }
    gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    return true;
}

const unsigned char* GpuReadbackRing::Read(QOpenGLExtraFunctions* gl, int w, int h, std::uint64_t key, bool wait)
{
    if(!gl || w < 1 || h < 1)
    {
        return nullptr;
    }
    if(!wait && Issue(gl, w, h, key))
    {
        if(const unsigned char* rgba = Latest(gl, key))
        {
            return rgba;
        }
    }

    /*-----------------------------------------------------*\
    | Older reads must not replace this one later.          |
    \*-----------------------------------------------------*/
    ForgetPending(gl);
    last_.resize((size_t)w * (size_t)h * 4u);
    gl->glPixelStorei(GL_PACK_ALIGNMENT, 1);
    gl->glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, last_.data());
    last_key_ = key;
    has_last_ = true;
    return last_.data();
}

void GpuReadbackRing::ForgetPending(QOpenGLExtraFunctions* gl)
{
    for(int i = 0; i < kSlots; i++)
    {
        if(slots_[i].fence)
        {
            gl->glDeleteSync(slots_[i].fence);
            slots_[i].fence = nullptr;
        }
        slots_[i].pending = false;
    }
}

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
            if(!Create(gl, slots_[i], bytes))
            {
                Release(gl);
                return false;
            }
        }
        bytes_ = bytes;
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
        const void* pixels = best->mapped;
        if(!pixels)
        {
            gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, best->pbo);
            pixels = gl->glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, bytes_, GL_MAP_READ_BIT);
        }
        if(pixels)
        {
            last_.resize((size_t)bytes_);
            std::memcpy(last_.data(), pixels, (size_t)bytes_);
            last_key_ = key;
            has_last_ = true;
        }
        if(!best->mapped)
        {
            if(pixels)
            {
                gl->glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
            }
            gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        }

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
