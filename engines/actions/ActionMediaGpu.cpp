// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionMediaGpu.h"
#include "gpu/EffectGpu.h"

#include <cstring>

namespace Action
{
namespace media_gpu
{

static constexpr int kAlphaGate = 16; /* matches SampleNearestAlpha (media.frag uses 16/255) */

struct Picture
{
    qint64              key = 0;
    EffectGpu::InputRef whole;
    EffectGpu::InputRef columns; /* one row: the brightest texel of each column */
};

static Picture MakePicture(const QImage& frame)
{
    const QImage rgba = frame.convertToFormat(QImage::Format_RGBA8888);
    const int w = rgba.width();
    const int h = rgba.height();
    const qsizetype row_bytes = (qsizetype)w * 4;
    const std::shared_ptr<EffectGpu::Input> whole   = std::make_shared<EffectGpu::Input>();
    const std::shared_ptr<EffectGpu::Input> columns = std::make_shared<EffectGpu::Input>();
    whole->width    = w;
    whole->height   = h;
    whole->pixels   = QByteArray(row_bytes * h, Qt::Uninitialized);
    columns->width  = w;
    columns->height = 1;
    columns->pixels = QByteArray(row_bytes, '\0');

    std::vector<int> best((size_t)w, -1);
    char* const top = columns->pixels.data();
    for(int y = 0; y < h; ++y)
    {
        const uchar* const line = rgba.constScanLine(y);
        std::memcpy(whole->pixels.data() + row_bytes * y, line, (size_t)row_bytes);
        for(int x = 0; x < w; ++x)
        {
            const uchar* const texel = line + x * 4;
            const int score = texel[3] * 3 + texel[0] + texel[1] + texel[2];
            if(texel[3] >= kAlphaGate && score > best[(size_t)x])
            {
                best[(size_t)x] = score;
                std::memcpy(top + x * 4, texel, 4);
            }
        }
    }
    Picture made;
    made.key     = frame.cacheKey();
    made.whole   = whole;
    made.columns = columns;
    return made;
}

bool SampleAtUvs(const QImage& frame,
                 const float* uv01,
                 const unsigned char* collapse_flags,
                 int count,
                 float* out_rgb,
                 unsigned char* out_lit)
{
    if(frame.isNull() || !uv01 || !out_rgb || !out_lit || count <= 0)
    {
        return false;
    }
    static const std::shared_ptr<EffectGpu::Shader> shader = EffectGpu::MakeShader(
        EffectGpu::ShaderFile("points.glsl") + EffectGpu::ShaderFile("media.frag"), QStringLiteral("media.frag"));
    if(EffectGpu::StateOf(shader) != EffectGpu::State::Ready)
    {
        return false;
    }

    static Picture picture;
    if(!picture.whole || picture.key != frame.cacheKey())
    {
        picture = MakePicture(frame);
    }
    const std::shared_ptr<EffectGpu::Input> list = EffectGpu::MakeList(count);
    float* const at = reinterpret_cast<float*>(list->pixels.data());
    for(int i = 0; i < count; ++i)
    {
        at[i * 4 + 0] = uv01[i * 2 + 0];
        at[i * 4 + 1] = uv01[i * 2 + 1];
        at[i * 4 + 2] = collapse_flags && collapse_flags[i] ? 1.0f : 0.0f;
    }
    const int size[4] = {picture.whole->width, picture.whole->height, 0, 0};
    EffectGpu::Job job;
    job.shader = shader;
    job.values = QByteArray(reinterpret_cast<const char*>(size), (qsizetype)sizeof(size));
    job.inputs = {list, picture.whole, picture.columns};
    job.count  = count;

    /* One output serves every clip and device: always this very answer. */
    static EffectGpu::Output output;
    const QByteArray rgba = output.Draw(job, 0, true);
    if(rgba.size() != (qsizetype)count * 4)
    {
        return false;
    }
    const uchar* const px = reinterpret_cast<const uchar*>(rgba.constData());
    for(int i = 0; i < count; ++i)
    {
        out_lit[i] = px[i * 4 + 3] > 0 ? 1 : 0;
        for(int c = 0; c < 3; ++c)
        {
            out_rgb[i * 3 + c] = px[i * 4 + c] / 255.0f;
        }
    }
    return true;
}

} // namespace media_gpu
} // namespace Action
