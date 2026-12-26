// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectGpu.h"
#include "GpuSupport.h"
#include "PluginLog.h"

#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QThread>
#include <QThreadPool>

#include <algorithm>
#include <chrono>
#include <condition_variable>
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
    std::uint64_t asked_key = 0;
    std::uint64_t done  = 0; /* and of the last one drawn, or given up on */
    std::uint64_t key   = 0; /* what `pixels` answers */
    QByteArray    pixels;
};
}

using namespace EffectGpu;

static constexpr int kHeaderBytes = 16; /* u_run */
/* Without a device (its driver is being updated, say): how long until the next try. */
static constexpr std::chrono::seconds kRetryAfter{2};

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
static bool                    g_skipped   = false; /* see TakeSkipped */
static int                     g_frame_depth = 0;   /* window thread */
static QHash<QByteArray, std::weak_ptr<Shader>> g_shaders;
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
static std::unique_ptr<QVulkanInstance> g_vulkan;   /* made on the window thread */
#endif

/*---------------------------------------------------------*\
| The drawing side: everything here lives on the thread.    |
\*---------------------------------------------------------*/
class EffectRenderer
{
public:
    /** Get the graphics device ready, so that the first effect needn't wait for it. */
    void WarmUp();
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
        QRhiTexture*                                below = nullptr; /* Job::below */
        std::unique_ptr<Kept>                       over;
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
        QRhiGraphicsPipeline* over     = nullptr;
        int                   row      = 0;
        int                   rows     = 0;
    };

    bool Start();
    void Drop();
    void Fail();
    bool MakeTarget(Target* target, const QSize& size, bool floats = false);
    std::unique_ptr<QRhiShaderResourceBindings> Bind(const Kept& kept, QRhiTexture* table);
    bool FillBuffer(std::unique_ptr<QRhiBuffer>* buffer, const QByteArray& bytes, QRhiResourceUpdateBatch* updates);
    bool Load(Kept* kept, const Job& job, int row, int count, QRhiTexture* below, QRhiResourceUpdateBatch* updates);
    bool LoadInputs(Kept* kept, const Job& job, QRhiResourceUpdateBatch* updates);
    QRhiSampler* SamplerFor(const Input& input);
    QRhiGraphicsPipeline* PipelineFor(const std::shared_ptr<Shader>& shader, QRhiShaderResourceBindings* bindings,
                                      bool floats = false);
    void Quad(QRhiCommandBuffer* commands, const QSize& target, const Call& call, QRhiShaderResourceBindings* bindings);
    void Record(QRhiCommandBuffer* commands, const std::vector<Request>& requests, std::vector<Call>* calls,
                QRhiReadbackResult* colours, QRhiReadbackResult* over, std::vector<QRhiReadbackResult>* pictures);
    void Forget();

    int                                              failures_ = 0; /* devices in a row that didn't draw a frame */
    std::chrono::steady_clock::time_point            retry_at_;
    std::unique_ptr<QRhi>                            rhi_; /* before everything made with it */
    QShader                                          vertex_;
    std::unique_ptr<QRhiRenderPassDescriptor>        passes_[2]; /* colours, floats */
    std::unique_ptr<QRhiSampler>                     samplers_[4];
    Target                                           colours_;  /* every job's points, row by row */
    Target                                           over_;     /* the same rows, for what is drawn over them */
    std::unordered_map<Output::Slot*, Kept>          kept_;
    std::unordered_map<const Shader*, Pipeline>      pipelines_;
};

bool EffectRenderer::Start()
{
    if(rhi_)
    {
        return true;
    }
#if defined(Q_OS_WIN)
    QRhiD3D11InitParams params;
#elif defined(Q_OS_MACOS)
    QRhiMetalInitParams params;
#else
    QRhiVulkanInitParams params;
    params.inst = g_vulkan.get();
#endif
    rhi_.reset(QRhi::create(GpuSupport::kApi, &params));
    if(!rhi_)
    {
        return false;
    }
    QFile file(QStringLiteral(":/shaders/viewport/fill.vert"));
    vertex_ = GpuSupport::Bake(QShader::VertexStage, QStringLiteral("fill.vert"),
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
    colours_ = Target();
    over_    = Target();
    passes_[0].reset();
    passes_[1].reset();
    for(std::unique_ptr<QRhiSampler>& sampler : samplers_)
    {
        sampler.reset();
    }
    rhi_.reset();
}

/** No frame came out of this device. The first time a new one is made at once: usually that is all. */
void EffectRenderer::Fail()
{
    Drop();
    ++failures_;
    if(failures_ > 1)
    {
        retry_at_ = std::chrono::steady_clock::now() + kRetryAfter;
    }
    if(failures_ == 2)
    {
        LOG_WARNING("[3DSpatial] Effects: no graphics device to draw with, trying again until there is one");
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    g_skipped = true;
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
        const bool below = !kept.textures[i];
        list.append(QRhiShaderResourceBinding::sampledTexture((int)i + 1, QRhiShaderResourceBinding::FragmentStage,
                                                              below ? kept.below : kept.textures[i].get(),
                                                              SamplerFor(below ? Input() : *kept.inputs[i])));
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
        if(kept->below && (int)i == job.below)
        {
            kept->textures[i].reset();
            continue;
        }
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

/** Everything one job needs, except the pipeline. */
bool EffectRenderer::Load(Kept* kept, const Job& job, int row, int count, QRhiTexture* below,
                          QRhiResourceUpdateBatch* updates)
{
    const int run[4] = {row, count, 0, 0};
    const QRhiBuffer* const  old_values = kept->values.get();
    const QRhiTexture* const old_table  = kept->table.texture.get();
    if(!FillBuffer(&kept->values, QByteArray(reinterpret_cast<const char*>(run), kHeaderBytes) + job.values, updates))
    {
        return false;
    }
    if(!job.table_shader)
    {
        kept->table = Target();
    }
    else if(!MakeTarget(&kept->table, job.table, true))
    {
        return false;
    }
    if(old_values != kept->values.get() || old_table != kept->table.texture.get() || kept->below != below)
    {
        kept->bindings.reset();
    }
    kept->below = below;
    return LoadInputs(kept, job, updates);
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
                            std::vector<Call>* calls, QRhiReadbackResult* colours, QRhiReadbackResult* over,
                            std::vector<QRhiReadbackResult>* pictures)
{
    QRhiResourceUpdateBatch* updates = rhi_->nextResourceUpdateBatch();
    int  rows    = 0;
    bool plain   = false; /* some want these colours, */
    bool covered = false; /* some what is drawn over them */
    for(std::size_t i = 0; i < requests.size(); ++i)
    {
        const Job& job  = requests[i].job;
        Call&      call = (*calls)[i];
        call.rows = job.count > 0 ? (job.count + kRow - 1) / kRow : job.picture.height();
        call.row  = job.count > 0 ? rows : 0;
        if(job.count > 0)
        {
            rows   += call.rows;
            plain   = plain || !job.over;
            covered = covered || job.over;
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
    const bool points_fit = rows > 0 && MakeTarget(&colours_, size) && (!covered || MakeTarget(&over_, size));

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
        if(job.count > 0 ? !points_fit : !MakeTarget(&kept.picture, job.picture))
        {
            continue;
        }
        if(!Load(&kept, job, call.row, job.count, nullptr, updates))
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
        if(job.over)
        {
            if(!kept.over)
            {
                kept.over = std::make_unique<Kept>();
            }
            if(!Load(kept.over.get(), *job.over, call.row, job.count, colours_.texture.get(), updates))
            {
                continue;
            }
            call.over = PipelineFor(job.over->shader, kept.over->bindings.get());
            if(!call.over)
            {
                continue;
            }
        }
        call.pipeline = PipelineFor(job.shader, kept.bindings.get());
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
        if(covered)
        {
            commands->beginPass(over_.target.get(), QColor(0, 0, 0, 0), {1.0f, 0});
            for(const Call& call : *calls)
            {
                if(call.over && call.pipeline)
                {
                    Call second = call;
                    second.pipeline = call.over;
                    Quad(commands, size, second, call.kept->over->bindings.get());
                }
            }
            commands->endPass();
            reads->readBackTexture(QRhiReadbackDescription(over_.texture.get()), over);
        }
        if(plain)
        {
            reads->readBackTexture(QRhiReadbackDescription(colours_.texture.get()), colours);
        }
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

void EffectRenderer::WarmUp()
{
    if(!Start())
    {
        Drop(); /* Draw tries again */
    }
}

void EffectRenderer::Draw(const std::vector<Request>& requests, std::vector<QByteArray>* pixels)
{
    pixels->assign(requests.size(), QByteArray());
    if(std::chrono::steady_clock::now() < retry_at_)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_skipped = true;
        return;
    }
    QRhiCommandBuffer* commands = nullptr;
    if(!Start() || rhi_->beginOffscreenFrame(&commands) != QRhi::FrameOpSuccess)
    {
        Fail();
        return;
    }
    std::vector<Call>               calls(requests.size());
    std::vector<QRhiReadbackResult> pictures(requests.size());
    QRhiReadbackResult              colours;
    QRhiReadbackResult              over;
    Record(commands, requests, &calls, &colours, &over, &pictures);

    /* Waits for the GPU, here and nowhere else. */
    if(rhi_->endOffscreenFrame() != QRhi::FrameOpSuccess)
    {
        LOG_WARNING("[3DSpatial] Effects: the graphics device was lost, starting again");
        Fail();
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
        const QByteArray& all = job.over ? over.data : colours.data;
        if(all.size() >= at + bytes)
        {
            (*pixels)[i] = all.mid(at, bytes);
        }
    }
    Forget();
}

/*---------------------------------------------------------*\
| The thread                                                |
\*---------------------------------------------------------*/
/** Metal's temporary objects go when this does. */
class DrawPool
{
#ifdef Q_OS_MACOS
public:
    DrawPool() : pool_(objc_autoreleasePoolPush()) {}
    ~DrawPool() { objc_autoreleasePoolPop(pool_); }
    DrawPool(const DrawPool&) = delete;
    DrawPool& operator=(const DrawPool&) = delete;

private:
    void* pool_;
#endif
};

class EffectThread : public QThread
{
protected:
    void run() override
    {
        EffectRenderer          renderer;
        std::vector<Request>    requests;
        std::vector<QByteArray> pixels;
        {
            [[maybe_unused]] const DrawPool pool;
            renderer.WarmUp();
        }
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
            {
                [[maybe_unused]] const DrawPool pool;
                renderer.Draw(requests, &pixels);
            }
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
};

static std::unique_ptr<EffectThread> g_thread;
static std::unique_ptr<QThreadPool>  g_compilers;

static void Compile(const std::shared_ptr<Shader>& shader)
{
    const QByteArray hash = QCryptographicHash::hash(shader->source, QCryptographicHash::Sha256).toHex().left(16);
    QString error;
    const QShader code = GpuSupport::Bake(QShader::FragmentStage, QStringLiteral("effect-") + QString::fromLatin1(hash),
                                          shader->source, &error);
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
    if(!g_open)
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
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    g_vulkan = std::make_unique<QVulkanInstance>();
    g_vulkan->setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
    if(!g_vulkan->create())
    {
        LOG_WARNING("[3DSpatial] GPU effects are off: no Vulkan driver (error %d)", (int)g_vulkan->errorCode());
        g_vulkan.reset();
        return;
    }
#endif
    g_compilers = std::make_unique<QThreadPool>();
    g_compilers->setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 4, 1, 4));
    g_thread = std::make_unique<EffectThread>();
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_open = true;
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
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    g_vulkan.reset();
#endif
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

/** With g_mutex held. */
static bool Queue(const std::shared_ptr<Output::Slot>& slot, const Job& job, std::uint64_t key)
{
    if(!g_open)
    {
        return false;
    }
    /* Ask for all of them at once: they compile side by side. */
    const bool ready = Need(job.shader) == State::Ready;
    const bool table = !job.table_shader || Need(job.table_shader) == State::Ready;
    const bool over  = !job.over || Need(job.over->shader) == State::Ready;
    if(!ready || !table || !over)
    {
        return false;
    }

    Request request;
    request.slot   = slot;
    request.job    = job;
    request.key    = key;
    request.number = ++slot->asked;
    slot->asked_key = key;
    for(Request& queued : g_queue)
    {
        if(queued.slot == slot)
        {
            queued = request; /* the thread is behind: only the newest matters */
            return true;
        }
    }
    g_queue.push_back(request);
    return true;
}

static QByteArray WaitFor(Output::Slot* slot, std::unique_lock<std::mutex>& lock)
{
    Submit();
    const std::uint64_t number = slot->asked;
    /* The limit only matters when a driver hangs. */
    g_done.wait_for(lock, std::chrono::seconds(5), [slot, number]() { return slot->done >= number || !g_open; });
    return slot->done >= number && slot->key == slot->asked_key ? slot->pixels : QByteArray();
}

QByteArray Output::Draw(const Job& job, std::uint64_t key, bool wait)
{
    std::unique_lock<std::mutex> lock(g_mutex);
    if(!Queue(slot_, job, key))
    {
        return QByteArray();
    }
    if(wait || slot_->key != key || slot_->pixels.isEmpty())
    {
        return WaitFor(slot_.get(), lock);
    }
    if(g_frame_depth == 0)
    {
        Submit();
    }
    return slot_->pixels;
}

bool Output::Ask(const Job& job, std::uint64_t key)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return Queue(slot_, job, key);
}

QByteArray Output::Take()
{
    std::unique_lock<std::mutex> lock(g_mutex);
    return WaitFor(slot_.get(), lock);
}
