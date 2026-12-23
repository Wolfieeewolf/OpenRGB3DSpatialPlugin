// SPDX-License-Identifier: GPL-2.0-or-later

#include "ViewportRenderer.h"
#include "gpu/GpuSupport.h"
#include "PluginLog.h"


#include <cstring>
#include <set>

/* Uniform blocks of one frame sit in one buffer; 256 is the largest offset step any GPU asks for. */
static constexpr std::size_t kBlockStep = 256;
static constexpr int kMaxTextures = 4;
static constexpr int kStyles = 4;

namespace
{
enum Program
{
    ProgramFlat,
    ProgramLine,
    ProgramDot,
    ProgramPicture,
    ProgramGridDot,
    ProgramGridGlow,
    ProgramFirstFill, /* from here on in GridShader's order */
    ProgramGridLight = ProgramFirstFill + (int)ViewportRenderer::GridShader::Light,
    ProgramCount,
};

struct ProgramInfo
{
    const char* vertex;
    const char* fragment;
    bool        instanced;      /* a four-corner strip for every record in the vertex buffer */
    int         attributes[4];  /* floats in each vertex input */
    int         textures;       /* in slots 1, 2, ... */
    const char* fragment_head;  /* goes in front of the fragment shader */

    int FloatsPerRecord() const { return attributes[0] + attributes[1] + attributes[2] + attributes[3]; }
};

/* std140, matches the Draw block in the shaders. */
struct DrawBlock
{
    float mvp[16];
    float view_size[2];
    float alpha;
    float size;
};
}

static const ProgramInfo kPrograms[ProgramCount] = {
    {"viewport/flat.vert", "viewport/flat.frag", false, {3, 3, 0, 0}, 0, nullptr},
    {"viewport/line.vert", "viewport/flat.frag", true, {3, 3, 3, 3}, 0, nullptr},
    {"viewport/dot.vert", "viewport/flat.frag", true, {3, 3, 0, 0}, 0, nullptr},
    {"viewport/picture.vert", "viewport/picture.frag", false, {3, 2, 0, 0}, 1, nullptr},
    {"viewport/grid_dot.vert", "viewport/flat.frag", true, {0, 0, 0, 0}, 2, nullptr},
    {"viewport/grid_dot.vert", "viewport/glow.frag", true, {0, 0, 0, 0}, 2, nullptr},
    {"viewport/fill.vert", "layers/volume.frag", false, {0, 0, 0, 0}, 4, "layers/layer.glsl"},
    {"viewport/fill.vert", "layers/frame.frag", false, {0, 0, 0, 0}, 4, "layers/layer.glsl"},
    {"viewport/fill.vert", "layers/screen_mirror.frag", false, {0, 0, 0, 0}, 4, "layers/layer.glsl"},
    {"viewport/fill.vert", "layers/reactive.frag", false, {0, 0, 0, 0}, 4, "layers/layer.glsl"},
    {"viewport/fill.vert", "layers/minecraft.frag", false, {0, 0, 0, 0}, 4, "layers/layer.glsl"},
    {"viewport/fill.vert", "layers/game_wrapper.frag", false, {0, 0, 0, 0}, 4, "layers/layer.glsl"},
    {"viewport/fill.vert", "viewport/grid_light.frag", false, {0, 0, 0, 0}, 3, nullptr},
};

struct ViewportRenderer::Call
{
    int program = 0;
    Style style = Style::Solid;
    bool opaque = false;             /* no blending: much faster where many dots overlap */
    QRhiBuffer* buffer = nullptr;    /* nullptr = this frame's vertices */
    std::size_t first_float = 0;
    int count = 0;                   /* vertices, or instances */
    std::size_t block = 0;
    std::size_t block_size = 0;
    QRhiTexture* textures[kMaxTextures] = {};
    QRhiTexture* target = nullptr;   /* fills only */
};

/** Everything made on one graphics device. */
struct ViewportRenderer::Gpu
{
    struct Pipeline
    {
        std::unique_ptr<QRhiGraphicsPipeline> pipeline;
        bool tried = false;
    };

    QRhi*                                     rhi = nullptr;
    QRhiRenderPassDescriptor*                 pass = nullptr;
    int                                       samples = 1;
    int                                       texture_turns = 1;
    std::unique_ptr<QRhiSampler>              smooth;
    std::unique_ptr<QRhiSampler>              exact;
    std::unique_ptr<QRhiTexture>              no_texture;
    std::unique_ptr<QRhiBuffer>               frame_vertices;
    std::unique_ptr<QRhiBuffer>               frame_blocks;
    std::unique_ptr<QRhiRenderPassDescriptor> fill_pass;
    Pipeline                                  pipelines[ProgramCount][kStyles][2]; /* style, opaque */
    std::set<QRhiResource*>                   kept; /* owned by meshes and textures */
    QRhiResourceUpdateBatch*                  updates = nullptr;

    /* The last frame's: its commands point at them. */
    std::vector<std::unique_ptr<QRhiTextureRenderTarget>>    fill_targets;
    std::vector<std::unique_ptr<QRhiShaderResourceBindings>> frame_bindings;

    ~Gpu()
    {
        for(QRhiResource* resource : kept)
        {
            resource->deleteLater();
        }
    }

    bool Create();
    void DropViewPipelines();
    QRhiShaderResourceBindings* BindingsFor(const Call& call);
    QRhiGraphicsPipeline* PipelineFor(const Call& call, QRhiShaderResourceBindings* bindings);
};

ViewportRenderer::GpuObject& ViewportRenderer::GpuObject::operator=(GpuObject&& other) noexcept
{
    if(this != &other)
    {
        Reset();
        gpu_ = std::move(other.gpu_);
        resource_ = other.resource_;
        other.gpu_.reset();
        other.resource_ = nullptr;
    }
    return *this;
}

void ViewportRenderer::GpuObject::Reset()
{
    if(const std::shared_ptr<Gpu> gpu = gpu_.lock())
    {
        gpu->kept.erase(resource_);
        resource_->deleteLater(); /* this frame may still draw it */
    }
    gpu_.reset();
    resource_ = nullptr;
}

ViewportRenderer::ViewportRenderer() = default;
ViewportRenderer::~ViewportRenderer() = default;

bool ViewportRenderer::Gpu::Create()
{
    smooth.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                 QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
    exact.reset(rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
                                QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
    no_texture.reset(rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1)));
    frame_vertices.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, 64 * 1024));
    frame_blocks.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 64 * kBlockStep));
    return smooth->create() && exact->create() && no_texture->create() && frame_vertices->create()
           && frame_blocks->create();
}

void ViewportRenderer::Gpu::DropViewPipelines()
{
    for(int program = 0; program < ProgramFirstFill; ++program)
    {
        for(Pipeline (&by_opaque)[2] : pipelines[program])
        {
            by_opaque[0] = Pipeline();
            by_opaque[1] = Pipeline();
        }
    }
}

bool ViewportRenderer::Initialize(QRhi* rhi, QRhiRenderTarget* target)
{
    const bool new_device = !gpu_ || gpu_->rhi != rhi;
    if(new_device)
    {
        Release();
        std::shared_ptr<Gpu> gpu = std::make_shared<Gpu>();
        gpu->rhi = rhi;
        gpu->texture_turns = rhi->backend() == QRhi::OpenGLES2 ? 3 : 1;
        if(!gpu->Create())
        {
            LOG_WARNING("[3DSpatial] The graphics driver refused what the 3D view needs");
            return false;
        }
        LOG_INFO("[3DSpatial] 3D view: %s on %s", rhi->backendName(), rhi->driverInfo().deviceName.constData());
        gpu_ = std::move(gpu);
    }
    if(gpu_->pass != target->renderPassDescriptor() || gpu_->samples != target->sampleCount())
    {
        gpu_->DropViewPipelines();
        gpu_->pass = target->renderPassDescriptor();
        gpu_->samples = target->sampleCount();
    }
    return new_device;
}

void ViewportRenderer::Release()
{
    fills_.clear();
    calls_.clear();
    gpu_.reset();
}

void ViewportRenderer::Keep(GpuObject& object, QRhiResource* resource)
{
    object.Reset();
    object.gpu_ = gpu_;
    object.resource_ = resource;
    gpu_->kept.insert(resource);
}

static int ProgramForShape(ViewportRenderer::Shape shape)
{
    switch(shape)
    {
        case ViewportRenderer::Shape::Lines: return ProgramLine;
        case ViewportRenderer::Shape::Dots:  return ProgramDot;
        default:                             return ProgramFlat;
    }
}

void ViewportRenderer::Upload(Mesh& mesh, Shape shape, const std::vector<float>& vertices)
{
    mesh.shape_ = shape;
    mesh.count_ = (int)(vertices.size() / (std::size_t)kPrograms[ProgramForShape(shape)].FloatsPerRecord());
    mesh.buffer_.Reset();
    if(!gpu_ || mesh.count_ == 0)
    {
        return;
    }
    std::unique_ptr<QRhiBuffer> buffer(gpu_->rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer,
                                                            (quint32)(vertices.size() * sizeof(float))));
    if(buffer->create())
    {
        gpu_->updates->uploadStaticBuffer(buffer.get(), vertices.data());
        Keep(mesh.buffer_, buffer.release());
    }
}

QRhiTexture* ViewportRenderer::CurrentTexture(const Texture& texture)
{
    return static_cast<QRhiTexture*>(texture.slots_[texture.current_].object.Get());
}

QRhiTexture* ViewportRenderer::NextSlot(Texture& texture, PixelFormat format, QSize size, bool is_target)
{
    texture.current_ = (texture.current_ + 1) % gpu_->texture_turns;
    Texture::Slot& slot = texture.slots_[texture.current_];
    if(slot.object.Get() && slot.size == size && slot.format == format)
    {
        return CurrentTexture(texture);
    }
    slot.object.Reset();
    const QRhiTexture::Format rhi_format = format == PixelFormat::Rgba8 ? QRhiTexture::RGBA8
                                           : format == PixelFormat::Rgba16F ? QRhiTexture::RGBA16F
                                                                            : QRhiTexture::RGBA32F;
    std::unique_ptr<QRhiTexture> made(gpu_->rhi->newTexture(
        rhi_format, size, 1, is_target ? QRhiTexture::Flags(QRhiTexture::RenderTarget) : QRhiTexture::Flags()));
    if(!made->create())
    {
        return nullptr;
    }
    Keep(slot.object, made.release());
    slot.size = size;
    slot.format = format;
    return CurrentTexture(texture);
}

void ViewportRenderer::Upload(Texture& texture, PixelFormat format, int width, int height, const void* pixels)
{
    if(!gpu_ || width < 1 || height < 1 || !pixels)
    {
        return;
    }
    if(QRhiTexture* target = NextSlot(texture, format, QSize(width, height), false))
    {
        const int pixel_bytes = format == PixelFormat::Rgba8 ? 4 : format == PixelFormat::Rgba16F ? 8 : 16;
        const QByteArray data(static_cast<const char*>(pixels), (qsizetype)width * height * pixel_bytes);
        const QRhiTextureUploadEntry whole(0, 0, QRhiTextureSubresourceUploadDescription(data));
        gpu_->updates->uploadTexture(target, QRhiTextureUploadDescription(whole));
    }
}

void ViewportRenderer::BeginFrame(const ViewportMat4& view_projection, QSize target_size)
{
    fills_.clear();
    calls_.clear();
    frame_vertices_.clear();
    frame_blocks_.clear();
    target_size_ = target_size;
    if(!gpu_)
    {
        return;
    }
    gpu_->fill_targets.clear();
    gpu_->frame_bindings.clear();
    gpu_->updates = gpu_->rhi->nextResourceUpdateBatch();
    /* Direct3D and Metal count depth from 0 to 1, OpenGL from -1 to 1. */
    ViewportMat4 correction;
    std::memcpy(correction.m, gpu_->rhi->clipSpaceCorrMatrix().constData(), sizeof(correction.m));
    view_projection_ = ViewportMath::Multiply(correction, view_projection);
}

std::size_t ViewportRenderer::AddBlock(const void* data, std::size_t size)
{
    const std::size_t at = frame_blocks_.size();
    frame_blocks_.resize(at + (size + kBlockStep - 1) / kBlockStep * kBlockStep);
    std::memcpy(frame_blocks_.data() + at, data, size);
    return at;
}

std::size_t ViewportRenderer::AddFrameVertices(const std::vector<float>& vertices)
{
    const std::size_t at = frame_vertices_.size();
    frame_vertices_.insert(frame_vertices_.end(), vertices.begin(), vertices.end());
    return at;
}

ViewportRenderer::Call& ViewportRenderer::AddCall(int program, const Look& look)
{
    DrawBlock block;
    const ViewportMat4 mvp = look.model ? ViewportMath::Multiply(view_projection_, *look.model) : view_projection_;
    std::memcpy(block.mvp, mvp.m, sizeof(block.mvp));
    block.view_size[0] = (float)target_size_.width();
    block.view_size[1] = (float)target_size_.height();
    block.alpha = look.alpha;
    block.size = look.size;

    Call call;
    call.program = program;
    call.style = look.style;
    call.opaque = look.style != Style::Glow && look.alpha >= 1.0f;
    call.block = AddBlock(&block, sizeof(block));
    call.block_size = sizeof(block);
    calls_.push_back(call);
    return calls_.back();
}

void ViewportRenderer::Draw(const Mesh& mesh, const Look& look)
{
    if(!mesh.IsValid())
    {
        return;
    }
    Call& call = AddCall(ProgramForShape(mesh.shape_), look);
    call.buffer = static_cast<QRhiBuffer*>(mesh.buffer_.Get());
    call.count = mesh.count_;
}

void ViewportRenderer::Draw(Shape shape, const std::vector<float>& vertices, const Look& look)
{
    const int program = ProgramForShape(shape);
    const int count = (int)(vertices.size() / (std::size_t)kPrograms[program].FloatsPerRecord());
    if(count == 0)
    {
        return;
    }
    Call& call = AddCall(program, look);
    call.first_float = AddFrameVertices(vertices);
    call.count = count;
}

void ViewportRenderer::DrawPicture(const Texture& texture, const std::vector<float>& vertices, const Look& look)
{
    if(!texture.IsValid())
    {
        return;
    }
    Call& call = AddCall(ProgramPicture, look);
    call.first_float = AddFrameVertices(vertices);
    call.count = (int)(vertices.size() / (std::size_t)kPrograms[ProgramPicture].FloatsPerRecord());
    call.textures[0] = CurrentTexture(texture);
}

void ViewportRenderer::FillGridColors(GridShader shader, Texture& colors, int width, int height,
                                      const void* block, std::size_t block_size,
                                      std::initializer_list<const Texture*> textures)
{
    if(!gpu_ || width < 1 || height < 1)
    {
        return;
    }
    Call call;
    call.program = ProgramFirstFill + (int)shader;
    call.opaque = true;
    call.count = 3;
    call.block = AddBlock(block, block_size);
    call.block_size = block_size;
    call.target = NextSlot(colors, PixelFormat::Rgba16F, QSize(width, height), true);
    int at = 0;
    for(const Texture* texture : textures)
    {
        if(texture && at < kMaxTextures)
        {
            call.textures[at] = CurrentTexture(*texture);
        }
        ++at;
    }
    if(call.target)
    {
        fills_.push_back(call);
    }
}

void ViewportRenderer::DrawGrid(const Texture& points, const Texture& colors, int count, const Look& look)
{
    if(!points.IsValid() || !colors.IsValid())
    {
        return;
    }
    Call& call = AddCall(look.style == Style::Glow ? ProgramGridGlow : ProgramGridDot, look);
    call.count = count;
    call.textures[0] = CurrentTexture(points);
    call.textures[1] = CurrentTexture(colors);
}

QRhiShaderResourceBindings* ViewportRenderer::Gpu::BindingsFor(const Call& call)
{
    const QRhiShaderResourceBinding::StageFlags stages =
        QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
    QVarLengthArray<QRhiShaderResourceBinding, kMaxTextures + 1> list;
    list.append(QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(0, stages, frame_blocks.get(),
                                                                          (quint32)call.block_size));
    for(int i = 0; i < kPrograms[call.program].textures; ++i)
    {
        QRhiTexture* texture = call.textures[i] ? call.textures[i] : no_texture.get();
        list.append(QRhiShaderResourceBinding::sampledTexture(
            i + 1, stages, texture, texture->format() == QRhiTexture::RGBA8 ? smooth.get() : exact.get()));
    }
    std::unique_ptr<QRhiShaderResourceBindings> made(rhi->newShaderResourceBindings());
    made->setBindings(list.cbegin(), list.cend());
    if(!made->create())
    {
        return nullptr;
    }
    frame_bindings.push_back(std::move(made));
    return frame_bindings.back().get();
}

static QByteArray ShaderSource(const char* path)
{
    return path ? GpuSupport::ShaderFile(QLatin1String(path)) : QByteArray();
}

static QString ShaderName(const char* path)
{
    return QString::fromLatin1(path).section(QLatin1Char('/'), -1);
}

/** Made on first use; nullptr when the shaders or the graphics driver refuse. */
QRhiGraphicsPipeline* ViewportRenderer::Gpu::PipelineFor(const Call& call, QRhiShaderResourceBindings* bindings)
{
    Pipeline& entry = pipelines[call.program][(int)call.style][call.opaque ? 1 : 0];
    if(entry.tried)
    {
        return entry.pipeline.get();
    }
    entry.tried = true;

    const ProgramInfo& info = kPrograms[call.program];
    const QShader vertex = GpuSupport::Bake(rhi->backend(), QShader::VertexStage, ShaderName(info.vertex),
                                            ShaderSource(info.vertex));
    const QShader fragment = GpuSupport::Bake(rhi->backend(), QShader::FragmentStage, ShaderName(info.fragment),
                                              ShaderSource(info.fragment_head) + ShaderSource(info.fragment));
    if(!vertex.isValid() || !fragment.isValid())
    {
        return nullptr;
    }

    QRhiVertexInputLayout input;
    QVarLengthArray<QRhiVertexInputAttribute, 4> attributes;
    quint32 at = 0;
    for(int i = 0; i < 4 && info.attributes[i] > 0; ++i)
    {
        attributes.append(QRhiVertexInputAttribute(0, i,
                                                   info.attributes[i] == 2 ? QRhiVertexInputAttribute::Float2
                                                                           : QRhiVertexInputAttribute::Float3,
                                                   at));
        at += (quint32)((std::size_t)info.attributes[i] * sizeof(float));
    }
    if(at > 0)
    {
        input.setBindings({QRhiVertexInputBinding(at, info.instanced ? QRhiVertexInputBinding::PerInstance
                                                                     : QRhiVertexInputBinding::PerVertex)});
        input.setAttributes(attributes.cbegin(), attributes.cend());
    }

    /* The view's own alpha stays 1: Wayland and composited X11 honour it, and the desktop would
       show through. */
    QRhiGraphicsPipeline::TargetBlend blend;
    blend.enable = !call.opaque;
    blend.srcColor = call.style == Style::Glow ? QRhiGraphicsPipeline::One : QRhiGraphicsPipeline::SrcAlpha;
    blend.dstColor = call.style == Style::Glow ? QRhiGraphicsPipeline::One : QRhiGraphicsPipeline::OneMinusSrcAlpha;
    blend.srcAlpha = QRhiGraphicsPipeline::Zero;
    blend.dstAlpha = QRhiGraphicsPipeline::One;

    std::unique_ptr<QRhiGraphicsPipeline> made(rhi->newGraphicsPipeline());
    made->setShaderStages({{QRhiShaderStage::Vertex, vertex}, {QRhiShaderStage::Fragment, fragment}});
    made->setVertexInputLayout(input);
    made->setTopology(info.instanced ? QRhiGraphicsPipeline::TriangleStrip : QRhiGraphicsPipeline::Triangles);
    made->setTargetBlends({blend});
    made->setDepthTest(!call.target && call.style != Style::OnTop);
    made->setDepthWrite(!call.target && call.style == Style::Solid);
    made->setSampleCount(call.target ? 1 : samples);
    made->setShaderResourceBindings(bindings);
    made->setRenderPassDescriptor(call.target ? fill_pass.get() : pass);
    if(!made->create())
    {
        LOG_WARNING("[3DSpatial] The graphics driver refused the shaders %s + %s", info.vertex, info.fragment);
        return nullptr;
    }
    entry.pipeline = std::move(made);
    return entry.pipeline.get();
}

void ViewportRenderer::Run(QRhiCommandBuffer* commands, const Call& call, QSize target_size)
{
    QRhiShaderResourceBindings* bindings = gpu_->BindingsFor(call);
    QRhiGraphicsPipeline* pipeline = bindings ? gpu_->PipelineFor(call, bindings) : nullptr;
    if(!pipeline)
    {
        return;
    }
    const ProgramInfo& info = kPrograms[call.program];
    commands->setGraphicsPipeline(pipeline);
    commands->setViewport(QRhiViewport(0, 0, (float)target_size.width(), (float)target_size.height()));
    const QRhiCommandBuffer::DynamicOffset block(0, (quint32)call.block);
    commands->setShaderResources(bindings, 1, &block);
    if(info.FloatsPerRecord() > 0)
    {
        const QRhiCommandBuffer::VertexInput vertices(call.buffer ? call.buffer : gpu_->frame_vertices.get(),
                                                      (quint32)(call.first_float * sizeof(float)));
        commands->setVertexInput(0, 1, &vertices);
    }
    if(info.instanced)
    {
        commands->draw(4, (quint32)call.count);
    }
    else
    {
        commands->draw((quint32)call.count);
    }
}

/** Send this frame's data to a buffer that only ever grows. */
static bool FillFrameBuffer(QRhiResourceUpdateBatch* updates, QRhiBuffer* buffer, const void* data, std::size_t bytes)
{
    if(bytes == 0)
    {
        return true;
    }
    if(buffer->size() < bytes)
    {
        buffer->setSize((quint32)(bytes + bytes / 2));
        if(!buffer->create())
        {
            return false;
        }
    }
    updates->updateDynamicBuffer(buffer, 0, (quint32)bytes, data);
    return true;
}

void ViewportRenderer::EndFrame(QRhiCommandBuffer* commands, QRhiRenderTarget* target, const QColor& clear)
{
    bool ready = false;
    if(gpu_)
    {
        ready = FillFrameBuffer(gpu_->updates, gpu_->frame_vertices.get(), frame_vertices_.data(),
                                frame_vertices_.size() * sizeof(float))
                && FillFrameBuffer(gpu_->updates, gpu_->frame_blocks.get(), frame_blocks_.data(),
                                   frame_blocks_.size());
        commands->resourceUpdate(gpu_->updates);
        gpu_->updates = nullptr;
    }
    if(ready)
    {
        for(const Call& call : fills_)
        {
            std::unique_ptr<QRhiTextureRenderTarget> fill(
                gpu_->rhi->newTextureRenderTarget({QRhiColorAttachment(call.target)}));
            if(!gpu_->fill_pass)
            {
                gpu_->fill_pass.reset(fill->newCompatibleRenderPassDescriptor());
            }
            fill->setRenderPassDescriptor(gpu_->fill_pass.get());
            if(!fill->create())
            {
                continue;
            }
            commands->beginPass(fill.get(), Qt::black, {1.0f, 0});
            Run(commands, call, call.target->pixelSize());
            commands->endPass();
            gpu_->fill_targets.push_back(std::move(fill));
        }
    }

    commands->beginPass(target, clear, {1.0f, 0});
    if(ready)
    {
        for(const Call& call : calls_)
        {
            Run(commands, call, target_size_);
        }
    }
    commands->endPass();
}
