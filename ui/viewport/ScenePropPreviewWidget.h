// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCENEPROPPREVIEWWIDGET_H
#define SCENEPROPPREVIEWWIDGET_H

#include "SceneProp3D.h"
#include "viewport/ViewportRenderer.h"

#include <QPoint>
#include <QRhiWidget>
#include <QString>

/** The small turnable picture of an object beside its settings. */
class ScenePropPreviewWidget : public QRhiWidget
{
    Q_OBJECT

public:
    explicit ScenePropPreviewWidget(QWidget* parent = nullptr);

    void setBoxPreview(float width_mm, float height_mm, float depth_mm,
                       unsigned int solid_rgb, unsigned int glass_rgb,
                       const ScenePropFaceKind faces[SceneProp3D::kFaceCount]);
    void setMeshPreview(float width_mm, float height_mm, float depth_mm,
                        unsigned int solid_rgb, unsigned int glass_rgb,
                        ScenePropFaceKind body_kind,
                        const QString& mesh_absolute_path);

protected:
    void initialize(QRhiCommandBuffer* commands) override;
    void render(QRhiCommandBuffer* commands) override;
    void releaseResources() override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    void rebuildGeometry();

    enum class Mode { Empty, Box, Mesh };

    Mode mode_ = Mode::Empty;
    float width_mm_ = 200.0f;
    float height_mm_ = 450.0f;
    float depth_mm_ = 450.0f;
    unsigned int solid_rgb_ = 0x555555u;
    unsigned int glass_rgb_ = 0x4AA8C8u;
    ScenePropFaceKind faces_[SceneProp3D::kFaceCount] = {};
    ScenePropFaceKind mesh_body_ = ScenePropFaceKind::Solid;
    QString mesh_path_;

    float yaw_deg_ = 35.0f;
    float pitch_deg_ = 25.0f;
    float fit_distance_ = 3.0f;   /* the whole object in view */
    float zoom_ = 1.0f;
    QPoint last_mouse_;

    bool geometry_stale_ = true;
    ViewportMat4 faces_model_;
    ViewportRenderer       renderer_;
    ViewportRenderer::Mesh faces_mesh_;
    ViewportRenderer::Mesh edges_mesh_;
};

#endif
