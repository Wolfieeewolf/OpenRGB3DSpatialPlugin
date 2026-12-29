// SPDX-License-Identifier: GPL-2.0-or-later

#include "GpuField.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

/** The block in field.glsl: each array entry takes four floats there. */
struct FieldBlock
{
    float           time;
    float           edge;
    float           size[2];
    float           params[GpuField::kMaxParams][4];
    GpuField::Place place;
    int             projection;
    int             room_layout;
    int             pad[2];
    float           lights[GpuField::kMaxLights + 2][4];
    float           proportions[4];
    float           press_info[4];
    GpuField::Press presses[GpuField::kMaxPresses];
    int             screen_count[4];
    GpuField::Screen screens[GpuField::kMaxScreens];
};
static_assert(sizeof(GpuField::Screen) == 6 * 4 * sizeof(float), "must match field.glsl");

/* The volumes of light: cells along an edge (swarm.glsl), and how many layers one particle can fill. */
static constexpr int kSwarmFine   = 64;
static constexpr int kSwarmCoarse = 8;
static constexpr int kSwarmReach  = 16;
static constexpr int kSwarmLayers = 24;
/* Particles side by side in their table (field.glsl). */
static constexpr int kTableWidth = 256;

static QSize VolumeSize(int edge)
{
    return QSize(edge, edge * edge);
}

void GpuField::SetParticles(int count)
{
    swarm_ = std::clamp(count, 0, kMaxParticles);
}

void GpuField::SetProportions(float x, float y, float z)
{
    proportions_[0] = x;
    proportions_[1] = y;
    proportions_[2] = z;
}

void GpuField::SetLights(const std::vector<Vector3D>& places, const Vector3D& room_low, const Vector3D& room_high, bool fill_room)
{
    const int count = std::min((int)places.size(), kMaxLights);
    Vector3D low  = count > 0 ? places[0] : room_low;
    Vector3D high = count > 0 ? places[0] : room_high;
    float gaps = 0.0f;
    for(int i = 0; i < count; ++i)
    {
        const Vector3D& at = places[(std::size_t)i];
        low  = {std::min(low.x, at.x), std::min(low.y, at.y), std::min(low.z, at.z)};
        high = {std::max(high.x, at.x), std::max(high.y, at.y), std::max(high.z, at.z)};
        float nearest = count > 1 ? std::numeric_limits<float>::max() : 0.0f;
        for(int k = 0; k < count; ++k)
        {
            const Vector3D& other = places[(std::size_t)k];
            if(k != i)
            {
                nearest = std::min(nearest, std::hypot((other.x - at.x) * proportions_[0], (other.y - at.y) * proportions_[1],
                                                       (other.z - at.z) * proportions_[2]));
            }
        }
        gaps += nearest;
        lights_[i][0] = at.x;
        lights_[i][1] = at.y;
        lights_[i][2] = at.z;
    }
    if(fill_room)
    {
        low  = room_low;
        high = room_high;
    }
    const float ends[2][4] = {{low.x, low.y, low.z, (float)count},
                              {high.x, high.y, high.z, count > 0 ? gaps / (float)count : 0.0f}};
    std::memcpy(lights_[kMaxLights], ends, sizeof(ends));
}

void GpuField::SetPresses(const std::vector<Press>& presses, float busy, float turn)
{
    const std::size_t count = std::min(presses.size(), presses_.size());
    std::copy(presses.begin(), presses.begin() + (std::ptrdiff_t)count, presses_.begin());
    press_info_[0] = (float)count;
    press_info_[1] = busy;
    press_info_[2] = turn;
}

void GpuField::SetScreens(const std::vector<Screen>& screens)
{
    const std::size_t count = std::min(screens.size(), screens_.size());
    std::copy(screens.begin(), screens.begin() + (std::ptrdiff_t)count, screens_.begin());
    screen_count_ = (int)count;
}

void GpuField::SetBody(const QString& body, const QString& label)
{
    if(body.trimmed().isEmpty())
    {
        shader_.reset();
        stages_.clear();
        ready_ = false;
        return;
    }
    const char* const last = kind_ == Kind::Volume ? "volume.glsl" : "screen.glsl";
    /* #line: an error names the line in the author's own file. */
    const QByteArray common = EffectGpu::ShaderFile("points.glsl") + EffectGpu::ShaderFile("field.glsl");
    const QByteArray author = common + EffectGpu::ShaderFile("vfx.glsl") + "#line 1\n" + body.toUtf8() + '\n';
    const bool particles = body.contains(QStringLiteral("particleMain("));
    const bool swarm     = particles && swarm_ > 0;
    const QByteArray reads = swarm ? "#define PARTICLES\n#define SWARM 3\n" : particles ? "#define PARTICLES\n" : "";
    const std::shared_ptr<EffectGpu::Shader> shader =
        EffectGpu::MakeShader(reads + author + EffectGpu::ShaderFile(last), label);
    stages_.clear();
    if(particles)
    {
        const int count = swarm ? swarm_ : kFewParticles;
        EffectGpu::Stage table;
        table.shader = EffectGpu::MakeShader(author + EffectGpu::ShaderFile("particles.glsl"), label);
        table.size   = QSize(std::min(count, kTableWidth), (count + kTableWidth - 1) / kTableWidth * 4);
        table.exact  = true;
        stages_.push_back(table);
    }
    if(swarm)
    {
        const QString name = QStringLiteral("particles");
        EffectGpu::Stage fine;
        fine.shader  = EffectGpu::MakeShader("#define PARTICLES\n" + common + EffectGpu::ShaderFile("swarm_draw.frag"), name);
        fine.corners = EffectGpu::MakeShader("#define PARTICLES\n" + EffectGpu::ShaderFile("field.glsl")
                                             + EffectGpu::ShaderFile("swarm_draw.vert"), name, true);
        fine.size    = VolumeSize(kSwarmFine);
        fine.count   = swarm_ * kSwarmLayers;
        EffectGpu::Stage coarse;
        coarse.shader = EffectGpu::MakeShader("#define PARTICLES\n#define SWARM 1\n" + common
                                              + EffectGpu::ShaderFile("swarm_coarse.frag"), name);
        coarse.size   = VolumeSize(kSwarmCoarse);
        EffectGpu::Stage reach;
        reach.shader = EffectGpu::MakeShader("#define PARTICLES\n#define SWARM 2\n" + common
                                             + EffectGpu::ShaderFile("swarm_reach.frag"), name);
        reach.size   = VolumeSize(kSwarmReach);
        stages_.insert(stages_.end(), {fine, coarse, reach});
    }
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
    ready_ = EffectGpu::StateOf(shader_) == EffectGpu::State::Ready;
    for(const EffectGpu::Stage& stage : stages_)
    {
        ready_ = EffectGpu::StateOf(stage.shader) == EffectGpu::State::Ready && ready_;
        ready_ = (!stage.corners || EffectGpu::StateOf(stage.corners) == EffectGpu::State::Ready) && ready_;
    }
    if(!ready_)
    {
        return false;
    }
    FieldBlock block = {};
    block.place      = Place();
    block.projection = -1;
    block.room_layout = room_layout_;
    block.time    = time_sec;
    block.edge    = (float)size_.width();
    block.size[0] = (float)size_.width();
    block.size[1] = (float)size_.height();
    for(int i = 0; i < std::min(count, kMaxParams); ++i)
    {
        block.params[i][0] = params[i];
    }
    std::copy(proportions_, proportions_ + 3, block.proportions);
    std::memcpy(block.lights, lights_, sizeof(lights_));
    std::memcpy(block.press_info, press_info_, sizeof(press_info_));
    std::memcpy(block.presses, presses_.data(), sizeof(presses_));
    block.screen_count[0] = screen_count_;
    std::copy(screens_.begin(), screens_.end(), block.screens);
    values_ = QByteArray(reinterpret_cast<const char*>(&block), (qsizetype)sizeof(block));
    return true;
}

QString GpuField::Error() const
{
    QString error = EffectGpu::ErrorOf(shader_);
    for(const EffectGpu::Stage& stage : stages_)
    {
        error = error.isEmpty() ? EffectGpu::ErrorOf(stage.shader) : error;
        error = error.isEmpty() ? EffectGpu::ErrorOf(stage.corners) : error;
    }
    return error;
}

EffectGpu::Job GpuField::MakeJob() const
{
    EffectGpu::Job job;
    job.shader = shader_;
    job.values = values_;
    job.inputs = {nullptr, media_};
    job.stages = stages_;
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
