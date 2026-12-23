// SPDX-License-Identifier: GPL-2.0-or-later

#include "GpuField.h"

#include <algorithm>
#include <cstring>

/** The block in field.glsl: each array entry takes four floats there. */
struct FieldBlock
{
    float           time;
    float           edge;
    float           size[2];
    float           params[GpuField::kMaxParams][4];
    GpuField::Place place;
    int             projection;
    int             pad[3];
};

void GpuField::SetBody(const QString& body, const QString& label)
{
    if(body.trimmed().isEmpty())
    {
        shader_.reset();
        table_shader_.reset();
        ready_ = false;
        return;
    }
    const char* const last = kind_ == Kind::Volume ? "volume.glsl" : kind_ == Kind::Screen ? "screen.glsl" : "strip.glsl";
    /* #line: an error names the line in the author's own file. */
    const QByteArray start = EffectGpu::ShaderFile("points.glsl") + EffectGpu::ShaderFile("field.glsl")
                             + EffectGpu::ShaderFile("vfx.glsl") + "#line 1\n" + body.toUtf8() + '\n';
    const bool particles = body.contains(QStringLiteral("particleMain("));
    const std::shared_ptr<EffectGpu::Shader> shader = EffectGpu::MakeShader(
        (particles ? QByteArray("#define PARTICLES\n") : QByteArray()) + start + EffectGpu::ShaderFile(last), label);
    table_shader_ = particles ? EffectGpu::MakeShader(start + EffectGpu::ShaderFile("particles.glsl"), label) : nullptr;
    if(shader != shader_)
    {
        shader_ = shader;
        ready_  = false;
        ++revision_;
    }
}

void GpuField::SetEdge(int cells)
{
    const int n = std::clamp(cells, 8, kMaxVolumeEdge);
    size_ = QSize(n, n * n);
}

void GpuField::SetSize(const QSize& size)
{
    size_ = size;
}

void GpuField::SetMedia(const QImage& image, bool repeat)
{
    if(image.isNull())
    {
        media_.reset();
        media_key_ = 0;
        return;
    }
    if(media_ && media_key_ == image.cacheKey() && media_repeat_ == repeat)
    {
        return;
    }
    QImage fitting = image;
    if(image.width() > kMaxMediaEdge || image.height() > kMaxMediaEdge)
    {
        fitting = image.scaled(kMaxMediaEdge, kMaxMediaEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    fitting.convertTo(QImage::Format_RGBA8888);
    const std::shared_ptr<EffectGpu::Input> made = std::make_shared<EffectGpu::Input>();
    made->width  = fitting.width();
    made->height = fitting.height();
    made->smooth = true;
    made->repeat = repeat;
    /* Rows of four-byte texels have no padding. */
    made->pixels = QByteArray(reinterpret_cast<const char*>(fitting.constBits()), fitting.sizeInBytes());
    media_        = made;
    media_key_    = image.cacheKey();
    media_repeat_ = repeat;
}

bool GpuField::Prepare(float time_sec, const float* params, int count)
{
    /* Ask for both at once: they compile side by side. */
    const bool table = !table_shader_ || EffectGpu::StateOf(table_shader_) == EffectGpu::State::Ready;
    ready_ = EffectGpu::StateOf(shader_) == EffectGpu::State::Ready && table;
    if(!ready_)
    {
        return false;
    }
    FieldBlock block = {};
    block.place      = Place();
    block.projection = -1;
    block.time    = time_sec;
    block.edge    = (float)size_.width();
    block.size[0] = (float)size_.width();
    block.size[1] = (float)size_.height();
    for(int i = 0; i < std::min(count, kMaxParams); ++i)
    {
        block.params[i][0] = params[i];
    }
    values_ = QByteArray(reinterpret_cast<const char*>(&block), (qsizetype)sizeof(block));
    return true;
}

QString GpuField::Error() const
{
    const QString error = EffectGpu::ErrorOf(shader_);
    return error.isEmpty() ? EffectGpu::ErrorOf(table_shader_) : error;
}

EffectGpu::Job GpuField::MakeJob() const
{
    EffectGpu::Job job;
    job.shader = shader_;
    job.values = values_;
    job.inputs = {nullptr, media_};
    job.table_shader = table_shader_;
    job.table        = QSize(kMaxParticles, 4);
    return job;
}

EffectGpu::InputRef GpuField::MakePoints(const float* points, int count) const
{
    const int axes = kind_ == Kind::Volume ? 3 : 2;
    const std::shared_ptr<EffectGpu::Input> list = EffectGpu::MakeList(count);
    float* const at = reinterpret_cast<float*>(list->pixels.data());
    for(int i = 0; i < count; ++i)
    {
        std::copy(points + i * axes, points + (i + 1) * axes, at + i * 4);
    }
    return list;
}

std::shared_ptr<EffectGpu::Job> GpuField::AtPoints(const Place& place, int projection) const
{
    if(!ready_)
    {
        return nullptr;
    }
    const std::shared_ptr<EffectGpu::Job> job = std::make_shared<EffectGpu::Job>(MakeJob());
    FieldBlock block;
    std::memcpy(&block, values_.constData(), sizeof(block));
    block.place      = place;
    block.projection = projection;
    job->values = QByteArray(reinterpret_cast<const char*>(&block), (qsizetype)sizeof(block));
    return job;
}

bool GpuField::Ask(const float* points, int count, EffectGpu::Output& output) const
{
    if(!ready_ || !points || count <= 0)
    {
        return false;
    }
    EffectGpu::Job job = MakeJob();
    job.inputs[0] = MakePoints(points, count);
    job.count     = count;
    return output.Ask(job, 0);
}

QByteArray GpuField::Picture(bool exact)
{
    if(!ready_)
    {
        return QByteArray();
    }
    EffectGpu::Job job = MakeJob();
    job.picture = size_;
    const std::uint64_t key = (revision_ << 32) ^ ((std::uint64_t)size_.width() << 16) ^ (std::uint64_t)size_.height();
    const QByteArray rgba = picture_.Draw(job, key, exact);
    return rgba.size() == (qsizetype)size_.width() * size_.height() * 4 ? rgba : QByteArray();
}

bool GpuField::Values(std::vector<float>* out, bool exact)
{
    if(!ready_)
    {
        return false;
    }
    EffectGpu::Job job = MakeJob();
    job.count = size_.width();
    const QByteArray rgba = picture_.Draw(job, (revision_ << 32) ^ (std::uint64_t)job.count, exact);
    if(rgba.size() != (qsizetype)job.count * 4)
    {
        return false;
    }
    out->resize((std::size_t)job.count);
    for(int i = 0; i < job.count; ++i)
    {
        (*out)[(std::size_t)i] = (uchar)rgba[i * 4] / 255.0f;
    }
    return true;
}
