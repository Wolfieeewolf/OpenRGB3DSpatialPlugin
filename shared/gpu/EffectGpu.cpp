// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectGpu.h"
#include "GpuSupport.h"
#include "PluginLog.h"

#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QOffscreenSurface>
#include <QThread>
#include <QThreadPool>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <utility>
#include <unordered_map>

#ifdef Q_OS_MACOS
extern "C" void* objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void* pool);
#endif

namespace EffectGpu
{
class Shader
{
public:
    QByteArray source;
    QString    label;
    /* Below: under g_mutex. */
    bool       started = false;
    State      state   = State::Compiling;
    QShader    code;
    QString    error;
};

struct Output::Slot
{
    /* All under g_mutex. */
    std::uint64_t asked = 0; /* number of the last job asked for */
    std::uint64_t done  = 0; /* and of the last one drawn, or given up on */
    std::uint64_t key   = 0; /* what `pixels` answers */
    QByteArray    pixels;
};
}

using namespace EffectGpu;

static constexpr int kHeaderBytes = 16; /* u_run */
static constexpr int kFinishBytes = 160; /* the block of finish.frag */
static constexpr int kMaxTries    = 5;  /* new devices in a row that didn't manage one frame */

struct Request
{
    std::shared_ptr<Output::Slot> slot;
    Job                           job;
    std::uint64_t                 key    = 0;
    std::uint64_t                 number = 0;
};

static std::mutex              g_mutex;
static std::condition_variable g_wake; /* the thread has something to do */
static std::condition_variable g_done; /* the thread drew something */
static std::vector<Request>    g_queue;
static bool                    g_submitted = false; /* the queue holds a whole frame */
static bool                    g_open      = false;
static bool                    g_broken    = false; /* no graphics device: stay off */
static bool                    g_skipped   = false; /* see TakeSkipped */
static int                     g_frame_depth = 0;   /* window thread */
static QRhi::Implementation    g_api = QRhi::Null;
static std::shared_ptr<Shader> g_finish;
static QHash<QByteArray, std::weak_ptr<Shader>> g_shaders;

/*---------------------------------------------------------*\
| The drawing side: everything here lives on the thread.    |
\*---------------------------------------------------------*/
class EffectRenderer
{
public:
    explicit EffectRenderer(QOffscreenSurface* surface) : surface_(surface) {}

    /** Draw them all and fill `pixels`; an empty one didn't work out. */
    void Draw(const std::vector<Request>& requests, std::vector<QByteArray>* pixels);

private:
    /** An off-screen picture to draw into. */
    struct Target
    {
        std::unique_ptr<QRhiTexture>             texture;
        std::unique_ptr<QRhiTextureRenderTarget> target;
    };
    /** What an Output keeps on the GPU from one frame to the next. */
    struct Kept
    {
        std::weak_ptr<Output::Slot>                 owner;
        std::unique_ptr<QRhiBuffer>                 values;
        std::vector<InputRef>                       inputs;
        std::vector<std::unique_ptr<QRhiTexture>>   textures;
        std::unique_ptr<QRhiShaderResourceBindings> bindings;
        std::unique_ptr<QRhiBuffer>                 finish_values;
        std::unique_ptr<QRhiShaderResourceBindings> finish_bindings;
        const QRhiTexture*                          finish_source = nullptr;
        Target                                      picture;
        Target                                      table;
        std::unique_ptr<QRhiShaderResourceBindings> table_bindings;
    };
    struct Pipeline
    {
        std::weak_ptr<Shader>                 shader;
        std::unique_ptr<QRhiGraphicsPipeline> pipeline; /* null: refused */
    };
    /** One draw call of the current frame. */
    struct Call
    {
        Kept*                 kept     = nullptr;
        QRhiGraphicsPipeline* pipeline = nullptr; /* null: skip */
        QRhiGraphicsPipeline* table    = nullptr; /* null: none needed */
        int                   row      = 0;
        int                   rows     = 0;
    };

    bool Start();
    void Drop();
    bool MakeTarget(Target* target, const QSize& size, bool floats = false);
    std::unique_ptr<QRhiShaderResourceBindings> Bind(const Kept& kept, QRhiTexture* table);
    bool FillBuffer(std::unique_ptr<QRhiBuffer>* buffer, const QByteArray& bytes, QRhiResourceUpdateBatch* updates);
    bool LoadInputs(Kept* kept, const Job& job, QRhiResourceUpdateBatch* updates);
    bool BindFinish(Kept* kept, const QByteArray& values, QRhiResourceUpdateBatch* updates);
    QRhiSampler* SamplerFor(const Input& input);
    QRhiGraphicsPipeline* PipelineFor(const std::shared_ptr<Shader>& shader, QRhiShaderResourceBindings* bindings,
                                      bool floats = false);
    void Quad(QRhiCommandBuffer* commands, const QSize& target, const Call& call, QRhiShaderResourceBindings* bindings);
    void Record(QRhiCommandBuffer* commands, const std::vector<Request>& requests, std::vector<Call>* calls,
                QRhiReadbackResult* colours, std::vector<QRhiReadbackResult>* pictures);
    void Forget();

    QOffscreenSurface*                               surface_;
    int                                              failures_ = 0;
    std::unique_ptr<QRhi>                            rhi_; /* before everything made with it */
    QShader                                          vertex_;
    std::unique_ptr<QRhiRenderPassDescriptor>        passes_[2]; /* colours, floats */
    std::unique_ptr<QRhiSampler>                     samplers_[4];
    Target                                           colours_;  /* every job's points, row by row */
    Target                                           finished_; /* the same after finish.frag */
    Kept                                             plain_;    /* finish.frag that changes nothing */
    std::unordered_map<Output::Slot*, Kept>          kept_;
    std::unordered_map<const Shader*, Pipeline>      pipelines_;
};

bool EffectRenderer::Start()
{
    if(rhi_)
    {
        return true;
    }
#ifdef Q_OS_WIN
    if(g_api == QRhi::D3D11)
    {
        QRhiD3D11InitParams params;
        rhi_.reset(QRhi::create(QRhi::D3D11, &params));
    }
#endif
#ifdef Q_OS_MACOS
    if(g_api == QRhi::Metal)
    {
        QRhiMetalInitParams params;
        rhi_.reset(QRhi::create(QRhi::Metal, &params));
    }
#endif
    if(g_api == QRhi::OpenGLES2 && surface_)
    {
        QRhiGles2InitParams params;
        params.fallbackSurface = surface_;
        rhi_.reset(QRhi::create(QRhi::OpenGLES2, &params));
    }
    if(!rhi_)
    {
        return false;
    }
    QFile file(QStringLiteral(":/shaders/viewport/fill.vert"));
    vertex_ = GpuSupport::Bake(rhi_->backend(), QShader::VertexStage, QStringLiteral("fill.vert"),
                               file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray());
    if(!vertex_.isValid())
    {
        return false;
    }
    LOG_INFO("[3DSpatial] Effects: %s on %s", rhi_->backendName(), rhi_->driverInfo().deviceName.constData());
    return true;
}

void EffectRenderer::Drop()
{
    kept_.clear();
    pipelines_.clear();
    plain_    = Kept();
    colours_  = Target();
    finished_ = Target();
    passes_[0].reset();
    passes_[1].reset();
    for(std::unique_ptr<QRhiSampler>& sampler : samplers_)
    {
        sampler.reset();
    }
    rhi_.reset();
}

bool EffectRenderer::MakeTarget(Target* target, const QSize& size, bool floats)
{
    if(target->texture && target->texture->pixelSize() == size)
    {
        return true;
    }
    *target = Target();
    const int limit = rhi_->resourceLimit(QRhi::TextureSizeMax);
    if(size.isEmpty() || size.width() > limit || size.height() > limit)
    {
        return false;
    }
    std::unique_ptr<QRhiTexture> texture(rhi_->newTexture(floats ? QRhiTexture::RGBA32F : QRhiTexture::RGBA8, size, 1,
                                                          QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
    if(!texture->create())
    {
        return false;
    }
    std::unique_ptr<QRhiTextureRenderTarget> made(
        rhi_->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(texture.get()))));
    std::unique_ptr<QRhiRenderPassDescriptor>& pass = passes_[floats ? 1 : 0];
    if(!pass)
    {
        pass.reset(made->newCompatibleRenderPassDescriptor());
    }
    made->setRenderPassDescriptor(pass.get());
    if(!made->create())
    {
        return false;
    }
    target->texture = std::move(texture);
    target->target  = std::move(made);
    return true;
}

bool EffectRenderer::FillBuffer(std::unique_ptr<QRhiBuffer>* buffer, const QByteArray& bytes,
                                QRhiResourceUpdateBatch* updates)
{
    if(!*buffer || (*buffer)->size() != (quint32)bytes.size())
    {
        buffer->reset(rhi_->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, (quint32)bytes.size()));
        if(!(*buffer)->create())
        {
            buffer->reset();
            return false;
        }
    }
    updates->updateDynamicBuffer(buffer->get(), 0, (quint32)bytes.size(), bytes.constData());
    return true;
}

QRhiSampler* EffectRenderer::SamplerFor(const Input& input)
{
    std::unique_ptr<QRhiSampler>& sampler = samplers_[(input.smooth ? 1 : 0) + (input.repeat ? 2 : 0)];
    if(!sampler)
    {
        const QRhiSampler::Filter filter = input.smooth ? QRhiSampler::Linear : QRhiSampler::Nearest;
        const QRhiSampler::AddressMode edge = input.repeat ? QRhiSampler::Repeat : QRhiSampler::ClampToEdge;
        sampler.reset(rhi_->newSampler(filter, filter, QRhiSampler::None, edge, edge));
        sampler->create();
    }
    return sampler.get();
}

static const InputRef& BlackTexel()
{
    static const InputRef black = []() {
        std::shared_ptr<Input> made = std::make_shared<Input>();
        made->width  = 1;
        made->height = 1;
        made->pixels = QByteArray("\0\0\0\xff", 4);
        return InputRef(made);
    }();
    return black;
}

/** The uniform block, the inputs and, unless null, the table. Null when the driver refuses. */
std::unique_ptr<QRhiShaderResourceBindings> EffectRenderer::Bind(const Kept& kept, QRhiTexture* table)
{
    QVarLengthArray<QRhiShaderResourceBinding, 5> list;
    list.append(QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, kept.values.get()));
    for(std::size_t i = 0; i < kept.textures.size(); ++i)
    {
        list.append(QRhiShaderResourceBinding::sampledTexture((int)i + 1, QRhiShaderResourceBinding::FragmentStage,
                                                              kept.textures[i].get(), SamplerFor(*kept.inputs[i])));
    }
    if(table)
    {
        list.append(QRhiShaderResourceBinding::sampledTexture((int)kept.textures.size() + 1,
                                                              QRhiShaderResourceBinding::FragmentStage, table,
                                                              SamplerFor(Input())));
    }
    std::unique_ptr<QRhiShaderResourceBindings> bindings(rhi_->newShaderResourceBindings());
    bindings->setBindings(list.cbegin(), list.cend());
    return bindings->create() ? std::move(bindings) : nullptr;
}

/** Upload the inputs that changed, and bind them. */
bool EffectRenderer::LoadInputs(Kept* kept, const Job& job, QRhiResourceUpdateBatch* updates)
{
    bool rebind = !kept->bindings || kept->inputs.size() != job.inputs.size();
    kept->inputs.resize(job.inputs.size());
    kept->textures.resize(job.inputs.size());
    for(std::size_t i = 0; i < job.inputs.size(); ++i)
    {
        const InputRef& input = job.inputs[i] ? job.inputs[i] : BlackTexel();
        const InputRef& old   = kept->inputs[i];
        if(kept->textures[i] && old == input)
        {
            continue;
        }
        const QSize size(input->width, input->height);
        const QRhiTexture::Format format = input->floats ? QRhiTexture::RGBA32F : QRhiTexture::RGBA8;
        std::unique_ptr<QRhiTexture>& texture = kept->textures[i];
        const bool fits = texture && texture->pixelSize() == size && texture->format() == format;
        rebind = rebind || !fits || !old || old->smooth != input->smooth || old->repeat != input->repeat;
        if(!fits)
        {
            const int limit = rhi_->resourceLimit(QRhi::TextureSizeMax);
            if(size.isEmpty() || size.width() > limit || size.height() > limit)
            {
                return false;
            }
            texture.reset(rhi_->newTexture(format, size));
            if(!texture->create())
            {
                texture.reset();
                return false;
            }
        }
        updates->uploadTexture(texture.get(), QRhiTextureUploadEntry(0, 0, QRhiTextureSubresourceUploadDescription(input->pixels)));
        kept->inputs[i] = input;
    }
    if(!rebind)
    {
        return true;
    }
    kept->table_bindings = job.table_shader ? Bind(*kept, nullptr) : nullptr;
    kept->bindings       = Bind(*kept, job.table_shader ? kept->table.texture.get() : nullptr);
    return kept->bindings && (kept->table_bindings || !job.table_shader);
}

bool EffectRenderer::BindFinish(Kept* kept, const QByteArray& values, QRhiResourceUpdateBatch* updates)
{
    const QRhiBuffer* const old = kept->finish_values.get();
    if(!FillBuffer(&kept->finish_values, values, updates))
    {
        return false;
    }
    if(kept->finish_bindings && old == kept->finish_values.get() && kept->finish_source == colours_.texture.get())
    {
        return true;
    }
    kept->finish_bindings.reset(rhi_->newShaderResourceBindings());
    kept->finish_bindings->setBindings({
        QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, kept->finish_values.get()),
        QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
                                                  colours_.texture.get(), SamplerFor(Input()))});
    kept->finish_source = colours_.texture.get();
    if(!kept->finish_bindings->create())
    {
        kept->finish_bindings.reset();
        return false;
    }
    return true;
}

QRhiGraphicsPipeline* EffectRenderer::PipelineFor(const std::shared_ptr<Shader>& shader,
                                                  QRhiShaderResourceBindings* bindings, bool floats)
{
    const std::unordered_map<const Shader*, Pipeline>::iterator found = pipelines_.find(shader.get());
    if(found != pipelines_.end() && found->second.shader.lock() == shader)
    {
        return found->second.pipeline.get();
    }
    Pipeline& entry = pipelines_[shader.get()];
    entry.shader = shader;
    entry.pipeline.reset(rhi_->newGraphicsPipeline());
    entry.pipeline->setShaderStages({{QRhiShaderStage::Vertex, vertex_}, {QRhiShaderStage::Fragment, shader->code}});
    entry.pipeline->setVertexInputLayout(QRhiVertexInputLayout());
    entry.pipeline->setShaderResourceBindings(bindings);
    entry.pipeline->setRenderPassDescriptor(passes_[floats ? 1 : 0].get());
    if(!entry.pipeline->create())
    {
        LOG_WARNING("[3DSpatial] Effect shader %s: the graphics driver refused it", shader->label.toUtf8().constData());
        entry.pipeline.reset();
    }
    return entry.pipeline.get();
}

void EffectRenderer::Quad(QRhiCommandBuffer* commands, const QSize& target, const Call& call,
                          QRhiShaderResourceBindings* bindings)
{
    /* Texture row `row` is gl_FragCoord.y = row + 0.5 with every API; only the viewport's own y,
       always counted from the bottom in QRhi, has to be turned round. */
    const int y = rhi_->isYUpInFramebuffer() ? call.row : target.height() - call.row - call.rows;
    commands->setGraphicsPipeline(call.pipeline);
    commands->setViewport(QRhiViewport(0.0f, (float)y, (float)target.width(), (float)call.rows));
    commands->setShaderResources(bindings);
    commands->draw(3); /* fill.vert */
}

void EffectRenderer::Record(QRhiCommandBuffer* commands, const std::vector<Request>& requests,
                            std::vector<Call>* calls, QRhiReadbackResult* colours,
                            std::vector<QRhiReadbackResult>* pictures)
{
    QRhiResourceUpdateBatch* updates = rhi_->nextResourceUpdateBatch();
    int  rows   = 0;
    bool finish = false;
    for(std::size_t i = 0; i < requests.size(); ++i)
    {
        const Job& job  = requests[i].job;
        Call&      call = (*calls)[i];
        call.rows = job.count > 0 ? (job.count + kRow - 1) / kRow : job.picture.height();
        call.row  = job.count > 0 ? rows : 0;
        if(job.count > 0)
        {
            rows  += call.rows;
            finish = finish || !job.finish.isEmpty();
        }
    }
    /* Grows at once, shrinks only when much too big: read back whole every frame. */
    int height = (rows + 3) / 4 * 4;
    if(colours_.texture && height <= colours_.texture->pixelSize().height()
       && height * 4 >= colours_.texture->pixelSize().height())
    {
        height = colours_.texture->pixelSize().height();
    }
    const QSize size(kRow, height);
    const bool points_fit = rows > 0 && MakeTarget(&colours_, size) && (!finish || MakeTarget(&finished_, size));

    for(std::size_t i = 0; i < requests.size(); ++i)
    {
        const Job& job  = requests[i].job;
        Call&      call = (*calls)[i];
        Kept&      kept = kept_[requests[i].slot.get()];
        if(kept.owner.lock() != requests[i].slot)
        {
            kept       = Kept();
            kept.owner = requests[i].slot;
        }
        const int run[4] = {call.row, job.count, 0, 0};
        const QByteArray values = QByteArray(reinterpret_cast<const char*>(run), kHeaderBytes) + job.values;
        if(job.count > 0 ? !points_fit : !MakeTarget(&kept.picture, job.picture))
        {
            continue;
        }
        const QRhiBuffer* const old = kept.values.get();
        if(!FillBuffer(&kept.values, values, updates))
        {
            continue;
        }
        const QRhiTexture* const old_table = kept.table.texture.get();
        if(!job.table_shader)
        {
            kept.table = Target();
        }
        else if(!MakeTarget(&kept.table, job.table, true))
        {
            continue;
        }
        if(old != kept.values.get() || old_table != kept.table.texture.get())
        {
            kept.bindings.reset();
        }
        if(!LoadInputs(&kept, job, updates) || (!job.finish.isEmpty() && !BindFinish(&kept, job.finish, updates)))
        {
            continue;
        }
        call.kept = &kept;
        if(job.table_shader)
        {
            call.table = PipelineFor(job.table_shader, kept.table_bindings.get(), true);
            if(!call.table)
            {
                continue;
            }
        }
        call.pipeline = PipelineFor(job.shader, kept.bindings.get());
    }
    if(finish && points_fit)
    {
        BindFinish(&plain_, QByteArray(kFinishBytes, '\0'), updates);
    }

    for(std::size_t i = 0; i < requests.size(); ++i)
    {
        const Call& call = (*calls)[i];
        if(!call.pipeline || !call.table)
        {
            continue;
        }
        Call table;
        table.pipeline = call.table;
        table.rows     = requests[i].job.table.height();
        commands->beginPass(call.kept->table.target.get(), QColor(0, 0, 0, 0), {1.0f, 0}, updates);
        updates = nullptr;
        Quad(commands, requests[i].job.table, table, call.kept->table_bindings.get());
        commands->endPass();
    }

    QRhiResourceUpdateBatch* reads = rhi_->nextResourceUpdateBatch();
    for(std::size_t i = 0; i < requests.size(); ++i)
    {
        const Call& call = (*calls)[i];
        if(requests[i].job.count > 0 || !call.pipeline)
        {
            continue;
        }
        commands->beginPass(call.kept->picture.target.get(), Qt::black, {1.0f, 0}, updates);
        updates = nullptr;
        Quad(commands, requests[i].job.picture, call, call.kept->bindings.get());
        commands->endPass();
        reads->readBackTexture(QRhiReadbackDescription(call.kept->picture.texture.get()), &(*pictures)[i]);
    }
    if(points_fit)
    {
        commands->beginPass(colours_.target.get(), QColor(0, 0, 0, 0), {1.0f, 0}, updates);
        updates = nullptr;
        for(std::size_t i = 0; i < requests.size(); ++i)
        {
            const Call& call = (*calls)[i];
            if(requests[i].job.count > 0 && call.pipeline)
            {
                Quad(commands, size, call, call.kept->bindings.get());
            }
        }
        commands->endPass();
        if(finish)
        {
            /* Copy everything, then the finished jobs over their own rows. */
            Call whole;
            whole.rows     = height;
            whole.pipeline = plain_.finish_bindings ? PipelineFor(g_finish, plain_.finish_bindings.get()) : nullptr;
            commands->beginPass(finished_.target.get(), QColor(0, 0, 0, 0), {1.0f, 0});
            if(whole.pipeline)
            {
                Quad(commands, size, whole, plain_.finish_bindings.get());
                for(std::size_t i = 0; i < requests.size(); ++i)
                {
                    Call call = (*calls)[i];
                    if(requests[i].job.finish.isEmpty() || !call.pipeline)
                    {
                        continue;
                    }
                    call.pipeline = whole.pipeline;
                    Quad(commands, size, call, call.kept->finish_bindings.get());
                }
            }
            commands->endPass();
        }
        reads->readBackTexture(QRhiReadbackDescription((finish ? finished_ : colours_).texture.get()), colours);
    }
    if(updates)
    {
        commands->resourceUpdate(updates);
    }
    commands->resourceUpdate(reads);
}

/** Let go of what belonged to outputs and shaders that are gone. */
void EffectRenderer::Forget()
{
    for(std::unordered_map<Output::Slot*, Kept>::iterator it = kept_.begin(); it != kept_.end();)
    {
        it = it->second.owner.expired() ? kept_.erase(it) : std::next(it);
    }
    for(std::unordered_map<const Shader*, Pipeline>::iterator it = pipelines_.begin(); it != pipelines_.end();)
    {
        it = it->second.shader.expired() ? pipelines_.erase(it) : std::next(it);
    }
}

void EffectRenderer::Draw(const std::vector<Request>& requests, std::vector<QByteArray>* pixels)
{
    pixels->assign(requests.size(), QByteArray());
    if(failures_ >= kMaxTries)
    {
        return;
    }
    QRhiCommandBuffer* commands = nullptr;
    if(!Start() || rhi_->beginOffscreenFrame(&commands) != QRhi::FrameOpSuccess)
    {
        Drop();
        if(++failures_ >= kMaxTries)
        {
            LOG_WARNING("[3DSpatial] GPU effects are off: no graphics device to draw them with");
            std::lock_guard<std::mutex> lock(g_mutex);
            g_broken = true;
        }
        return;
    }
    std::vector<Call>               calls(requests.size());
    std::vector<QRhiReadbackResult> pictures(requests.size());
    QRhiReadbackResult              colours;
    Record(commands, requests, &calls, &colours, &pictures);

    /* Waits for the GPU, here and nowhere else. */
    if(rhi_->endOffscreenFrame() != QRhi::FrameOpSuccess)
    {
        LOG_WARNING("[3DSpatial] Effects: the graphics device was lost, starting again");
        Drop();
        ++failures_;
        return;
    }
    failures_ = 0;
    for(std::size_t i = 0; i < requests.size(); ++i)
    {
        const Job&  job  = requests[i].job;
        const Call& call = calls[i];
        if(!call.pipeline)
        {
            continue;
        }
        if(job.count == 0)
        {
            (*pixels)[i] = pictures[i].data;
            continue;
        }
        const qsizetype at    = (qsizetype)call.row * kRow * 4;
        const qsizetype bytes = (qsizetype)job.count * 4;
        if(colours.data.size() >= at + bytes)
        {
            (*pixels)[i] = colours.data.mid(at, bytes);
        }
    }
    Forget();
}

/*---------------------------------------------------------*\
| The thread                                                |
\*---------------------------------------------------------*/
class EffectThread : public QThread
{
public:
    explicit EffectThread(QOffscreenSurface* surface) : surface_(surface) {}

protected:
    void run() override
    {
        EffectRenderer          renderer(surface_);
        std::vector<Request>    requests;
        std::vector<QByteArray> pixels;
        for(;;)
        {
            {
                std::unique_lock<std::mutex> lock(g_mutex);
                g_wake.wait(lock, []() { return !g_open || g_submitted; });
                if(!g_open)
                {
                    return;
                }
                requests.swap(g_queue);
                g_submitted = false;
            }
#ifdef Q_OS_MACOS
            void* const pool = objc_autoreleasePoolPush();
#endif
            renderer.Draw(requests, &pixels);
#ifdef Q_OS_MACOS
            objc_autoreleasePoolPop(pool);
#endif
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                for(std::size_t i = 0; i < requests.size(); ++i)
                {
                    Output::Slot& slot = *requests[i].slot;
                    slot.done = requests[i].number;
                    if(!pixels[i].isEmpty())
                    {
                        slot.key    = requests[i].key;
                        slot.pixels = pixels[i];
                    }
                }
            }
            g_done.notify_all();
            requests.clear();
        }
    }

private:
    QOffscreenSurface* surface_;
};

static std::unique_ptr<QOffscreenSurface> g_surface; /* OpenGL needs one, made on the window thread */
static std::unique_ptr<EffectThread>      g_thread;
static std::unique_ptr<QThreadPool>       g_compilers;

static void Compile(const std::shared_ptr<Shader>& shader)
{
    const QByteArray hash = QCryptographicHash::hash(shader->source, QCryptographicHash::Sha256).toHex().left(16);
    QString error;
    const QShader code = GpuSupport::Bake(g_api, QShader::FragmentStage,
                                          QStringLiteral("effect-") + QString::fromLatin1(hash), shader->source, &error);
    if(!code.isValid())
    {
        LOG_WARNING("[3DSpatial] Effect shader %s failed: %s", shader->label.toUtf8().constData(),
                    error.toUtf8().constData());
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    shader->code  = code;
    shader->error = error;
    shader->state = code.isValid() ? State::Ready : State::Failed;
}

/** With g_mutex held. */
static State Need(const std::shared_ptr<Shader>& shader)
{
    if(!shader)
    {
        return State::Failed;
    }
    if(!g_open || g_broken)
    {
        return State::Failed;
    }
    if(!shader->started)
    {
        shader->started = true;
        g_compilers->start([shader]() { Compile(shader); });
    }
    g_skipped = g_skipped || shader->state == State::Compiling;
    return shader->state;
}

Lifetime::Lifetime()
{
    if(!GpuSupport::QtMatches())
    {
        return; /* the plugin says so when it loads */
    }
    switch(GpuSupport::WidgetApi())
    {
        case QRhiWidget::Api::Direct3D11: g_api = QRhi::D3D11;     break;
        case QRhiWidget::Api::Metal:      g_api = QRhi::Metal;     break;
        default:                          g_api = QRhi::OpenGLES2; break;
    }
    if(g_api == QRhi::OpenGLES2)
    {
        g_surface.reset(QRhiGles2InitParams::newFallbackSurface());
    }
    g_compilers = std::make_unique<QThreadPool>();
    g_compilers->setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 4, 1, 4));
    g_thread = std::make_unique<EffectThread>(g_surface.get());
    g_finish = MakeShader(ShaderFile("finish.frag"), QStringLiteral("finish.frag"));
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_open   = true;
        g_broken = false;
        Need(g_finish); /* nearly every effect wants it */
    }
    g_thread->start();
}

Lifetime::~Lifetime()
{
    if(!g_thread)
    {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_open = false;
        g_queue.clear();
        g_submitted = false;
    }
    g_wake.notify_all();
    g_done.notify_all();
    g_thread->wait();
    g_thread.reset();
    /* A compile can't be stopped half way, and its code must not be unloaded under it. */
    g_compilers->clear();
    g_compilers.reset();
    g_finish.reset();
    g_surface.reset();
}

/** With g_mutex held. */
static void Submit()
{
    if(!g_queue.empty())
    {
        g_submitted = true;
        g_wake.notify_all();
    }
}

FrameScope::FrameScope()
{
    ++g_frame_depth;
}

FrameScope::~FrameScope()
{
    if(--g_frame_depth == 0)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        Submit();
    }
}

bool EffectGpu::TakeSkipped()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return std::exchange(g_skipped, false);
}

std::shared_ptr<Shader> EffectGpu::MakeShader(const QByteArray& source, const QString& label)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_shaders.removeIf([](const QHash<QByteArray, std::weak_ptr<Shader>>::iterator& it) { return it.value().expired(); });
    std::weak_ptr<Shader>& known = g_shaders[source];
    std::shared_ptr<Shader> shader = known.lock();
    if(!shader)
    {
        shader = std::make_shared<Shader>();
        shader->source = source;
        shader->label  = label;
        known = shader;
    }
    return shader;
}

State EffectGpu::StateOf(const std::shared_ptr<Shader>& shader)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return Need(shader);
}

QString EffectGpu::ErrorOf(const std::shared_ptr<Shader>& shader)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return shader ? shader->error : QString();
}

QByteArray EffectGpu::ShaderFile(const char* name)
{
    return GpuSupport::ShaderFile(QStringLiteral("effects/") + QLatin1String(name));
}

std::shared_ptr<Input> EffectGpu::MakeList(int texels)
{
    std::shared_ptr<Input> list = std::make_shared<Input>();
    list->width  = std::clamp(texels, 1, kRow);
    list->height = (std::max(texels, 1) + kRow - 1) / kRow;
    list->floats = true;
    list->pixels = QByteArray((qsizetype)list->width * list->height * 4 * (qsizetype)sizeof(float), '\0');
    return list;
}

Output::Output() : slot_(std::make_shared<Slot>())
{
}

Output::~Output() = default;

QByteArray Output::Draw(const Job& job, std::uint64_t key, bool wait)
{
    std::unique_lock<std::mutex> lock(g_mutex);
    if(!g_open || g_broken)
    {
        return QByteArray();
    }
    if(Need(job.shader) != State::Ready || (!job.finish.isEmpty() && Need(g_finish) != State::Ready)
       || (job.table_shader && Need(job.table_shader) != State::Ready))
    {
        return QByteArray();
    }

    Request request;
    request.slot   = slot_;
    request.job    = job;
    request.key    = key;
    request.number = ++slot_->asked;
    bool replaced = false;
    for(Request& queued : g_queue)
    {
        if(queued.slot == slot_)
        {
            queued   = request; /* the thread is behind: only the newest matters */
            replaced = true;
            break;
        }
    }
    if(!replaced)
    {
        g_queue.push_back(request);
    }

    const bool have = slot_->key == key && !slot_->pixels.isEmpty();
    if(wait || !have)
    {
        Submit();
        const std::uint64_t number = request.number;
        Slot* const slot = slot_.get();
        /* The limit only matters when a driver hangs. */
        g_done.wait_for(lock, std::chrono::seconds(5), [slot, number]() { return slot->done >= number || !g_open; });
        if(slot->done < number || slot->key != key)
        {
            return QByteArray();
        }
    }
    else if(g_frame_depth == 0)
    {
        Submit();
    }
    return slot_->pixels;
}
