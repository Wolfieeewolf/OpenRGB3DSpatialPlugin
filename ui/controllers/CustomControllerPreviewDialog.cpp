// SPDX-License-Identifier: GPL-2.0-or-later

#include "CustomControllerPreviewDialog.h"
#include "CustomControllerDialog.h"
#include "ControllerLayout3D.h"
#include "LEDViewport3D.h"
#include "GridSpaceUtils.h"
#include "PluginUiUtils.h"
#include "VirtualController3D.h"
#include "ui_CustomControllerPreviewDialog.h"
#include "viewport/ViewportGLFormat.h"
#include <QPushButton>
#include <QShowEvent>
#include <QHideEvent>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace
{
struct WorldBox
{
    Vector3D lo{0.0f, 0.0f, 0.0f};
    Vector3D hi{0.0f, 0.0f, 0.0f};
    bool valid = false;
};

WorldBox LedWorldBox(ControllerTransform* transform)
{
    WorldBox box;
    ControllerLayout3D::MarkWorldPositionsDirty(transform);
    ControllerLayout3D::UpdateWorldPositions(transform);
    for(const LEDPosition3D& led : transform->led_positions)
    {
        const Vector3D& p = led.world_position;
        if(!box.valid)
        {
            box.lo = box.hi = p;
            box.valid = true;
            continue;
        }
        box.lo = {std::min(box.lo.x, p.x), std::min(box.lo.y, p.y), std::min(box.lo.z, p.z)};
        box.hi = {std::max(box.hi.x, p.x), std::max(box.hi.y, p.y), std::max(box.hi.z, p.z)};
    }
    return box;
}

/* Keep the layout over the floor (and not under it) after a gizmo move; never re-centres. */
void KeepOverFloor(ControllerTransform* transform, int grid_x, int grid_z)
{
    const WorldBox box = LedWorldBox(transform);
    if(!box.valid)
    {
        return;
    }
    Vector3D& pos = transform->transform.position;
    if(box.lo.x < 0.0f) pos.x -= box.lo.x;
    else if(box.hi.x > grid_x) pos.x -= box.hi.x - grid_x;
    if(box.lo.z < 0.0f) pos.z -= box.lo.z;
    else if(box.hi.z > grid_z) pos.z -= box.hi.z - grid_z;
    if(box.lo.y < 0.0f) pos.y -= box.lo.y;
    ControllerLayout3D::MarkWorldPositionsDirty(transform);
    ControllerLayout3D::UpdateWorldPositions(transform);
}
} // namespace

CustomControllerPreviewDialog::CustomControllerPreviewDialog(QWidget* parent)
    : QDialog(parent),
      ui(new Ui::CustomControllerPreviewDialog),
      source_editor(nullptr)
{
    ui->setupUi(this);
    setWindowFlags(windowFlags() | Qt::Tool);
    resize(860, 640);
    PluginUiApplyMutedSecondaryLabel(ui->hintLabel);
    ui->mainLayout->setStretch(1, 1);

    QVBoxLayout* viewport_layout = new QVBoxLayout(ui->viewportHost);
    viewport_layout->setContentsMargins(0, 0, 0, 0);
    viewport = new LEDViewport3D(ui->viewportHost);
    ViewportGLFormat::ApplyToWidget(viewport);
    viewport->setFocusPolicy(Qt::StrongFocus);
    viewport->installViewportKeyboardShortcuts(this);
    viewport->SetShowRoomGuideLabels(false);
    viewport->SetShowRoomGridOverlay(false);
    viewport->SetReferencePoints(nullptr);
    viewport->SetDisplayPlanes(nullptr);
    viewport->SetRoomDimensions(0.0f, 0.0f, 0.0f, false);
    viewport_layout->addWidget(viewport);

    connect(viewport, &LEDViewport3D::ControllerPositionChanged, this,
            [this](int, float x, float y, float z)
            {
                if(transforms.empty() || !transforms[0])
                {
                    return;
                }

                transforms[0]->transform.position.x = x;
                transforms[0]->transform.position.y = y;
                transforms[0]->transform.position.z = z;
                ClampTransformToPreviewGrid();
                viewport->UpdateGizmoPosition();
                viewport->update();
            });
    connect(viewport, &LEDViewport3D::ControllerRotationChanged, this,
            [this](int, float x, float y, float z)
            {
                if(transforms.empty() || !transforms[0])
                {
                    return;
                }

                transforms[0]->transform.rotation.x = x;
                transforms[0]->transform.rotation.y = y;
                transforms[0]->transform.rotation.z = z;
                ControllerLayout3D::MarkWorldPositionsDirty(transforms[0].get());
                ControllerLayout3D::UpdateWorldPositions(transforms[0].get());
                viewport->update();
            });

    connect(ui->refreshButton, &QPushButton::clicked, this, [this]()
    {
        if(!source_editor)
        {
            return;
        }
        UpdatePreview(
            source_editor,
            source_editor->GetControllerName().trimmed().toStdString(),
            source_editor->GetGridWidth(),
            source_editor->GetGridHeight(),
            source_editor->GetGridDepth(),
            source_editor->GetSpacingX(),
            source_editor->GetSpacingY(),
            source_editor->GetSpacingZ(),
            source_editor->GetLayoutGridScaleMm(),
            source_editor->GetLEDMappings(),
            false);
    });
    connect(ui->closeButton, &QPushButton::clicked, this, &QDialog::close);

    color_timer = new QTimer(this);
    color_timer->setTimerType(Qt::CoarseTimer);
    color_timer->setInterval(200);
    connect(color_timer, &QTimer::timeout, this, &CustomControllerPreviewDialog::RefreshPreviewColors);
}

CustomControllerPreviewDialog::~CustomControllerPreviewDialog()
{
    if(color_timer)
    {
        color_timer->stop();
    }

    source_editor = nullptr;

    delete ui;
    ui = nullptr;
}

void CustomControllerPreviewDialog::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);
    if(viewport)
    {
        viewport->SetViewportPaintingEnabled(true);
        viewport->setFocus(Qt::OtherFocusReason);
        viewport->update();
    }
    if(color_timer && !color_timer->isActive())
    {
        color_timer->start();
    }
}

void CustomControllerPreviewDialog::hideEvent(QHideEvent* event)
{
    QDialog::hideEvent(event);
    if(viewport)
    {
        viewport->SetViewportPaintingEnabled(false);
    }
    if(color_timer)
    {
        color_timer->stop();
    }
}

void CustomControllerPreviewDialog::UpdatePreview(CustomControllerDialog* editor,
                                                  const std::string& name,
                                                  int grid_w,
                                                  int grid_h,
                                                  int grid_d,
                                                  float spacing_x_mm,
                                                  float spacing_y_mm,
                                                  float spacing_z_mm,
                                                  float grid_scale_mm,
                                                  const std::vector<GridLEDMapping>& mappings,
                                                  bool recenter_transform)
{
    source_editor = editor;
    RebuildPreviewScene(name, grid_w, grid_h, grid_d, spacing_x_mm, spacing_y_mm, spacing_z_mm, grid_scale_mm, mappings,
                        recenter_transform);
}

void CustomControllerPreviewDialog::RefreshPreviewColors()
{
    if(!viewport)
    {
        return;
    }

    viewport->UpdateColors();
    viewport->update();
}

void CustomControllerPreviewDialog::RefreshPreviewFromEditor()
{
    if(!source_editor || !viewport)
    {
        return;
    }

    RebuildPreviewScene(
        source_editor->GetControllerName().trimmed().toStdString(),
        source_editor->GetGridWidth(),
        source_editor->GetGridHeight(),
        source_editor->GetGridDepth(),
        source_editor->GetSpacingX(),
        source_editor->GetSpacingY(),
        source_editor->GetSpacingZ(),
        source_editor->GetLayoutGridScaleMm(),
        source_editor->GetLEDMappings(),
        false);
}

void CustomControllerPreviewDialog::RebuildPreviewScene(const std::string& name,
                                                         int grid_w,
                                                         int grid_h,
                                                         int grid_d,
                                                         float spacing_x_mm,
                                                         float spacing_y_mm,
                                                         float spacing_z_mm,
                                                         float grid_scale_mm,
                                                         const std::vector<GridLEDMapping>& mappings,
                                                         bool recenter_transform)
{
    Vector3D saved_position{0.0f, 0.0f, 0.0f};
    Rotation3D saved_rotation{0.0f, 0.0f, 0.0f};
    const bool had_transform = !transforms.empty() && transforms[0];
    if(had_transform)
    {
        saved_position = transforms[0]->transform.position;
        saved_rotation = transforms[0]->transform.rotation;
    }

    transforms.clear();
    virtual_controller.reset();

    const std::string display_name = name.empty() ? std::string("[Preview]") : name;
    std::vector<float> column_widths;
    std::vector<float> row_heights;
    std::vector<float> layer_depths;
    std::vector<std::string> layer_names;
    std::vector<CustomControllerLightBlocker> blockers;
    if(source_editor)
    {
        column_widths = source_editor->GetColumnWidthsMm();
        row_heights   = source_editor->GetRowHeightsMm();
        layer_depths  = source_editor->GetLayerDepthsMm();
        layer_names   = source_editor->GetLayerNames();
        blockers      = source_editor->GetLightBlockers();
    }
    const std::vector<float> column_widths_for_scale = column_widths;
    virtual_controller = std::make_unique<VirtualController3D>(
        display_name, grid_w, grid_h, grid_d, mappings, spacing_x_mm, spacing_y_mm, spacing_z_mm, blockers,
        std::move(column_widths), std::move(row_heights), std::move(layer_depths), std::move(layer_names),
        source_editor ? source_editor->GetLedsPerCluster() : 1);

    std::unique_ptr<ControllerTransform> transform = std::make_unique<ControllerTransform>();
    transform->controller = nullptr;
    transform->virtual_controller = virtual_controller.get();
    transform->transform.position = had_transform ? saved_position : Vector3D{0.0f, 0.0f, 0.0f};
    transform->transform.rotation = had_transform ? saved_rotation : Rotation3D{0.0f, 0.0f, 0.0f};
    transform->transform.scale = {1.0f, 1.0f, 1.0f};
    transform->hidden_by_virtual = false;
    transform->led_spacing_mm_x = spacing_x_mm;
    transform->led_spacing_mm_y = spacing_y_mm;
    transform->led_spacing_mm_z = spacing_z_mm;
    transform->granularity = -1;
    transform->item_idx = -1;
    transform->display_color = 0x00FFFFFF;
    /* Floor squares follow the layout's own cell spacing, so they line up with the LED cells. */
    float preview_scale_mm = spacing_x_mm > 0.0f ? spacing_x_mm : grid_scale_mm;
    if(!column_widths_for_scale.empty())
    {
        float total = 0.0f;
        for(float w : column_widths_for_scale)
        {
            total += w;
        }
        preview_scale_mm = total / static_cast<float>(column_widths_for_scale.size());
    }
    preview_scale_mm = std::max(1.0f, preview_scale_mm);
    transform->led_positions = virtual_controller->GenerateLEDPositions(preview_scale_mm);

    /* Square floor a buffer bigger than the layout on every side; the layout hovers a little. */
    const Vector3D keep_position = transform->transform.position;
    transform->transform.position = {0.0f, 0.0f, 0.0f};
    const WorldBox box = LedWorldBox(transform.get());
    const float dx = box.valid ? box.hi.x - box.lo.x : 1.0f;
    const float dy = box.valid ? box.hi.y - box.lo.y : 1.0f;
    const float dz = box.valid ? box.hi.z - box.lo.z : 1.0f;
    const float buffer = std::max(2.0f, std::ceil(std::max({dx, dy, dz}) * 0.25f));
    preview_grid_x = static_cast<int>(std::ceil(std::max(dx, dz) + 2.0f * buffer));
    preview_grid_z = preview_grid_x;
    preview_grid_y = static_cast<int>(std::ceil(dy + 2.0f * buffer));
    if(recenter_transform || !had_transform)
    {
        transform->transform.position = {preview_grid_x * 0.5f - (box.lo.x + box.hi.x) * 0.5f,
                                         std::max(1.0f, buffer * 0.5f) - box.lo.y,
                                         preview_grid_z * 0.5f - (box.lo.z + box.hi.z) * 0.5f};
        ControllerLayout3D::MarkWorldPositionsDirty(transform.get());
        ControllerLayout3D::UpdateWorldPositions(transform.get());
    }
    else
    {
        transform->transform.position = keep_position;
        KeepOverFloor(transform.get(), preview_grid_x, preview_grid_z);
    }

    transforms.push_back(std::move(transform));

    viewport->SetGridDimensions(preview_grid_x, preview_grid_y, preview_grid_z);
    viewport->SetGridScaleMM(preview_scale_mm);
    viewport->SetGridSnapEnabled(false);
    viewport->SetControllerTransforms(&transforms);
    viewport->SelectController(0); /* gizmo on, to move it about */
    viewport->UpdateGizmoPosition();
    RefreshPreviewColors();
    FrameCameraOnLayout();

    ui->hintLabel->setText(tr("%1 · %2 LED(s) · Drag to orbit · Right-drag to pan · Wheel to zoom")
                            .arg(QString::fromStdString(display_name))
                            .arg(static_cast<int>(mappings.size())));
}

void CustomControllerPreviewDialog::ClampTransformToPreviewGrid()
{
    if(transforms.empty() || !transforms[0])
    {
        return;
    }

    KeepOverFloor(transforms[0].get(), preview_grid_x, preview_grid_z);
}

void CustomControllerPreviewDialog::FrameCameraOnLayout()
{
    /* Everything in view by default (the floor grid and the layout hovering above it); zoom and
       pan from there. Fit a sphere around it all into the narrower of the two view angles. */
    Vector3D lo{0.0f, 0.0f, 0.0f};
    Vector3D hi{static_cast<float>(preview_grid_x), 0.0f, static_cast<float>(preview_grid_z)};
    if(!transforms.empty() && transforms[0])
    {
        for(const LEDPosition3D& led : transforms[0]->led_positions)
        {
            const Vector3D& p = led.world_position;
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
    }
    const Vector3D target{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
    const float dx = hi.x - lo.x;
    const float dy = hi.y - lo.y;
    const float dz = hi.z - lo.z;
    const float radius = std::max(1.0f, 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz));
    const float aspect = (viewport && viewport->height() > 0)
                             ? static_cast<float>(viewport->width()) / static_cast<float>(viewport->height())
                             : 1.0f;
    const float aspect_ok = std::clamp(aspect, 0.75f, 2.5f); /* not laid out yet on first open */
    const float half_v = ViewportGLFormat::kDefaultFovyDegrees * 0.5f * 3.14159265f / 180.0f;
    const float half_h = std::atan(std::tan(half_v) * aspect_ok);
    const float half = std::min(half_v, half_h);
    const float distance = radius / std::sin(half) * 1.05f;
    viewport->SetCamera(distance, 45.0f, 28.0f, target.x, target.y, target.z);
}
