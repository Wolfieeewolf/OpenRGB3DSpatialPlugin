// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef VIEWPORTRENDERER_H
#define VIEWPORTRENDERER_H

#include "viewport/ViewportMath.h"

#include <QColor>
#include <QSize>

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

class QRhi;
class QRhiBuffer;
class QRhiCommandBuffer;
class QRhiRenderTarget;
class QRhiResource;
class QRhiTexture;

/** The only place in the 3D view that talks to the graphics API, through QRhi (Direct3D, Metal or
 *  OpenGL).
 *
 *  Scene code says what to draw between BeginFrame and EndFrame; EndFrame sends it all to the
 *  GPU in that order. Meshes and textures know the graphics device they were made on: when Qt
 *  gives the view a new one (it moved to another window) they turn invalid by themselves and the
 *  scene fills them again. They can be dropped at any time.
 *  Shaders are in resources/shaders/viewport/. */
class ViewportRenderer
{
    struct Gpu;

public:
    enum class Shape
    {
        Triangles,
        Lines, /* pairs of points, Look::size pixels wide */
        Dots,  /* squares facing the camera, Look::size pixels wide */
    };

    enum class Style
    {
        Solid,      /* hides what is behind it */
        SeeThrough, /* hidden by what is in front, but hides nothing itself */
        OnTop,      /* always visible */
        Glow,       /* see-through, and adds its light to what is behind it */
    };

    enum class PixelFormat
    {
        Rgba8,   /* smoothed between pixels */
        Rgba16F, /* read pixel by pixel */
        Rgba32F, /* read pixel by pixel */
    };

    struct Look
    {
        Style style = Style::Solid;
        float alpha = 1.0f;
        float size = 1.0f;
        const ViewportMat4* model = nullptr;
    };

    /** Owns one GPU object. */
    class GpuObject
    {
    public:
        GpuObject() = default;
        ~GpuObject() { Reset(); }
        GpuObject(GpuObject&& other) noexcept { *this = std::move(other); }
        GpuObject& operator=(GpuObject&& other) noexcept;
        void Reset();
        /** nullptr once the device it was made on is gone. */
        QRhiResource* Get() const { return gpu_.expired() ? nullptr : resource_; }

    private:
        friend class ViewportRenderer;
        std::weak_ptr<Gpu> gpu_;
        QRhiResource* resource_ = nullptr;
    };

    /** Vertices kept on the GPU, for what doesn't change from frame to frame. */
    class Mesh
    {
    public:
        bool IsValid() const { return buffer_.Get() && count_ > 0; }

    private:
        friend class ViewportRenderer;
        GpuObject buffer_;
        Shape shape_ = Shape::Triangles;
        int count_ = 0;
    };

    /** A picture. On OpenGL each upload goes into the next of three GPU textures: refilling the one
     *  the GPU may still be reading made the driver wait (tens of ms while a game keeps the GPU
     *  busy). Other APIs sort that out themselves and use one. */
    class Texture
    {
    public:
        bool IsValid() const { return slots_[current_].object.Get() != nullptr; }

    private:
        friend class ViewportRenderer;
        struct Slot
        {
            GpuObject object;
            QSize size;
            PixelFormat format = PixelFormat::Rgba8;
        };
        Slot slots_[3];
        int current_ = 0;
    };

    ViewportRenderer();
    ~ViewportRenderer();
    ViewportRenderer(const ViewportRenderer&) = delete;
    ViewportRenderer& operator=(const ViewportRenderer&) = delete;

    /** From QRhiWidget::initialize(). True when the graphics device is a new one: what was uploaded
     *  before is gone. */
    bool Initialize(QRhi* rhi, QRhiRenderTarget* target);
    /** From QRhiWidget::releaseResources(). */
    void Release();

    /** Everything below only between BeginFrame and EndFrame. */
    void BeginFrame(const ViewportMat4& view_projection, QSize target_size);

    /** Fill a kept mesh: x y z r g b for each vertex. */
    void Upload(Mesh& mesh, Shape shape, const std::vector<float>& vertices);
    void Upload(Texture& texture, PixelFormat format, int width, int height, const void* pixels);

    void Draw(const Mesh& mesh, const Look& look);
    /** Vertices for this frame only. */
    void Draw(Shape shape, const std::vector<float>& vertices, const Look& look);
    /** Two triangles, x y z u v for each vertex. */
    void DrawPicture(const Texture& texture, const std::vector<float>& vertices, const Look& look);

    /** Room grid colours: run a grid shader once per texel of `colors` (kept until filled again).
     *  `block` is the shader's uniform block; `textures` go to its texture slots 1, 2, ... */
    enum class GridShader
    {
        /* One effect layer; same order as GpuRoomGridOverlayLayer::Kind. */
        LayerVolume,
        LayerFrame,
        LayerScreenMirror,
        LayerReactive,
        LayerMinecraft,
        LayerGameWrapper,
        Light,
    };
    void FillGridColors(GridShader shader, Texture& colors, int width, int height,
                        const void* block, std::size_t block_size,
                        std::initializer_list<const Texture*> textures);
    /** One dot per texel of `points`; Style::Glow draws them round and soft. */
    void DrawGrid(const Texture& points, const Texture& colors, int count, const Look& look);

    /** Clear the target and draw everything asked for since BeginFrame. */
    void EndFrame(QRhiCommandBuffer* commands, QRhiRenderTarget* target, const QColor& clear = Qt::black);

private:
    struct Call;
    Call& AddCall(int program, const Look& look);
    std::size_t AddBlock(const void* data, std::size_t size);
    std::size_t AddFrameVertices(const std::vector<float>& vertices);
    void Run(QRhiCommandBuffer* commands, const Call& call, QSize target_size);
    void Keep(GpuObject& object, QRhiResource* resource);
    /** The next slot of `texture`, ready to be filled; nullptr when the driver refuses. */
    QRhiTexture* NextSlot(Texture& texture, PixelFormat format, QSize size, bool is_target);
    static QRhiTexture* CurrentTexture(const Texture& texture);

    std::shared_ptr<Gpu>       gpu_;
    std::vector<Call>          fills_;
    std::vector<Call>          calls_;
    std::vector<float>         frame_vertices_;
    std::vector<unsigned char> frame_blocks_;
    ViewportMat4               view_projection_;
    QSize                      target_size_;
};

#endif
