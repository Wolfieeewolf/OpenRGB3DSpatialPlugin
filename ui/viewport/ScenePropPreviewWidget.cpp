// SPDX-License-Identifier: GPL-2.0-or-later

#include "ScenePropPreviewWidget.h"

#include "GridSpaceUtils.h"
#include "gpu/GpuSupport.h"
#include "viewport/MeshGeometry.h"
#include "viewport/MeshImport.h"
#include "viewport/ScenePropMeshCache.h"
#include "viewport/ViewportLabels.h"
#include "viewport/ViewportMath.h"

#include <QMouseEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

static void UnpackRgb(unsigned int rgb, float* r, float* g, float* b)
{
    *r = ((rgb >> 16) & 0xFF) / 255.0f;
    *g = ((rgb >> 8) & 0xFF) / 255.0f;
    *b = (rgb & 0xFF) / 255.0f;
}

ScenePropPreviewWidget::ScenePropPreviewWidget(QWidget* parent)
    : QRhiWidget(parent)
{
    setApi(GpuSupport::WidgetApi());
    setSampleCount(4);
    setFixedSize(220, 180);
    setFocusPolicy(Qt::StrongFocus);
    AddQtMismatchNote(this);
    for(int i = 0; i < SceneProp3D::kFaceCount; ++i)
    {
        faces_[i] = ScenePropFaceKind::Solid;
    }
}

void ScenePropPreviewWidget::setBoxPreview(float width_mm, float height_mm, float depth_mm,
                                           unsigned int solid_rgb, unsigned int glass_rgb,
                                           const ScenePropFaceKind faces[SceneProp3D::kFaceCount])
{
    mode_ = Mode::Box;
    width_mm_ = std::max(1.0f, width_mm);
    height_mm_ = std::max(1.0f, height_mm);
    depth_mm_ = std::max(1.0f, depth_mm);
    solid_rgb_ = solid_rgb & 0x00FFFFFFu;
    glass_rgb_ = glass_rgb & 0x00FFFFFFu;
    for(int i = 0; i < SceneProp3D::kFaceCount; ++i)
    {
        faces_[i] = faces ? faces[i] : ScenePropFaceKind::Solid;
    }
    mesh_path_.clear();
    geometry_stale_ = true;
    update();
}

void ScenePropPreviewWidget::setMeshPreview(float width_mm, float height_mm, float depth_mm,
                                            unsigned int solid_rgb, unsigned int glass_rgb,
                                            ScenePropFaceKind body_kind,
                                            const QString& mesh_absolute_path)
{
    mode_ = mesh_absolute_path.isEmpty() ? Mode::Empty : Mode::Mesh;
    width_mm_ = std::max(1.0f, width_mm);
    height_mm_ = std::max(1.0f, height_mm);
    depth_mm_ = std::max(1.0f, depth_mm);
    solid_rgb_ = solid_rgb & 0x00FFFFFFu;
    glass_rgb_ = glass_rgb & 0x00FFFFFFu;
    mesh_body_ = body_kind;
    mesh_path_ = mesh_absolute_path;
    geometry_stale_ = true;
    update();
}

void ScenePropPreviewWidget::initialize(QRhiCommandBuffer* /*commands*/)
{
    if(GpuSupport::QtMatches() && renderer_.Initialize(rhi(), renderTarget()))
    {
        geometry_stale_ = true;
    }
}

void ScenePropPreviewWidget::releaseResources()
{
    renderer_.Release();
}

void ScenePropPreviewWidget::rebuildGeometry()
{
    std::vector<float> faces;
    std::vector<float> edges;
    faces_model_ = ViewportMath::Identity();

    const float scale = DEFAULT_GRID_SCALE_MM;
    const float w = MMToGridUnits(width_mm_, scale);
    const float h = MMToGridUnits(height_mm_, scale);
    const float d = MMToGridUnits(depth_mm_, scale);
    const float hw = w * 0.5f;
    const float hh = h * 0.5f;
    const float hd = d * 0.5f;
    const float span = std::max(w, std::max(h, d));
    distance_ = std::max(2.0f, span * 1.8f);

    float sr, sg, sb, gr, gg, gb;
    UnpackRgb(solid_rgb_, &sr, &sg, &sb);
    UnpackRgb(glass_rgb_, &gr, &gg, &gb);
    const float br = 0.12f, bg = 0.12f, bb = 0.14f;

    if(mode_ == Mode::Box)
    {
        for(int face_i = 0; face_i < SceneProp3D::kFaceCount; ++face_i)
        {
            Vector3D corners[4];
            SceneProp3D::FaceLocalCorners((ScenePropFace)face_i, hw, hh, hd, corners);
            float r = sr, g = sg, b = sb;
            if(faces_[face_i] == ScenePropFaceKind::Glass)
            {
                r = gr; g = gg; b = gb;
            }
            else if(faces_[face_i] == ScenePropFaceKind::Blocker)
            {
                r = br; g = bg; b = bb;
            }
            MeshGeometry::PushQuadAsTris(faces,
                                         corners[0].x, corners[0].y, corners[0].z,
                                         corners[1].x, corners[1].y, corners[1].z,
                                         corners[2].x, corners[2].y, corners[2].z,
                                         corners[3].x, corners[3].y, corners[3].z,
                                         r, g, b);
        }
    }
    else if(mode_ == Mode::Mesh)
    {
        const MeshImport::TriangleMesh* mesh =
            ScenePropMeshCache::instance()->GetOrLoad(mesh_path_.toStdString());
        if(mesh && !mesh->empty())
        {
            float r = sr, g = sg, b = sb;
            if(mesh_body_ == ScenePropFaceKind::Glass)
            {
                r = gr; g = gg; b = gb;
            }
            else if(mesh_body_ == ScenePropFaceKind::Blocker)
            {
                r = br; g = bg; b = bb;
            }
            MeshImport::AppendUnitTriangles(*mesh, faces, r, g, b);
            faces_model_ = ViewportMath::Scale(w, h, d);
        }
    }

    MeshGeometry::AppendAxisAlignedBoxEdges(edges, -hw, -hh, -hd, hw, hh, hd,
                                            0.85f, 0.85f, 0.55f);

    renderer_.Upload(faces_mesh_, ViewportRenderer::Shape::Triangles, faces);
    renderer_.Upload(edges_mesh_, ViewportRenderer::Shape::Lines, edges);
}

void ScenePropPreviewWidget::render(QRhiCommandBuffer* commands)
{
    if(!commands || !GpuSupport::QtMatches())
    {
        return;
    }
    const float aspect = std::max(0.1f, (float)width() / std::max(1, height()));
    const ViewportMat4 projection = ViewportMath::Perspective(40.0f, aspect, 0.05f, 100000.0f);
    const float yaw = yaw_deg_ * 3.14159265f / 180.0f;
    const float pitch = pitch_deg_ * 3.14159265f / 180.0f;
    const ViewportVec3 eye = {
        distance_ * std::cos(pitch) * std::sin(yaw),
        distance_ * std::sin(pitch),
        distance_ * std::cos(pitch) * std::cos(yaw),
    };
    const ViewportMat4 view = ViewportMath::LookAt(eye, {0, 0, 0}, {0, 1, 0});
    renderer_.BeginFrame(ViewportMath::Multiply(projection, view), renderTarget()->pixelSize());
    if(geometry_stale_)
    {
        geometry_stale_ = false;
        rebuildGeometry();
    }
    if(mode_ != Mode::Empty)
    {
        const bool glass = mode_ == Mode::Mesh && mesh_body_ == ScenePropFaceKind::Glass;
        renderer_.Draw(faces_mesh_, {glass ? ViewportRenderer::Style::SeeThrough : ViewportRenderer::Style::Solid,
                                     glass ? 0.28f : 0.72f, 1.0f, &faces_model_});
        renderer_.Draw(edges_mesh_, {ViewportRenderer::Style::Solid, 0.9f});
    }
    renderer_.EndFrame(commands, renderTarget(), QColor::fromRgbF(0.12f, 0.13f, 0.15f));
}

void ScenePropPreviewWidget::mousePressEvent(QMouseEvent* event)
{
    last_mouse_ = event->pos();
}

void ScenePropPreviewWidget::mouseMoveEvent(QMouseEvent* event)
{
    if(!(event->buttons() & Qt::LeftButton))
    {
        return;
    }
    const QPoint d = event->pos() - last_mouse_;
    last_mouse_ = event->pos();
    yaw_deg_ += d.x() * 0.4f;
    pitch_deg_ = std::clamp(pitch_deg_ - d.y() * 0.4f, -85.0f, 85.0f);
    update();
}

void ScenePropPreviewWidget::wheelEvent(QWheelEvent* event)
{
    const float steps = event->angleDelta().y() / 120.0f;
    distance_ = std::clamp(distance_ * std::pow(0.9f, steps), 0.5f, 5000.0f);
    update();
}
