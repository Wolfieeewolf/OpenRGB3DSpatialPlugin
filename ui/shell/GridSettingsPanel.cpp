// SPDX-License-Identifier: GPL-2.0-or-later

#include "GridSettingsPanel.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginUiUtils.h"
#include "ControllerLayout3D.h"
#include "EffectSliderPromote.h"
#include "ui_GridSettingsPanel.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QFont>
#include <QLabel>
#include <QSlider>
#include <algorithm>
#include <cmath>
#include <exception>
#include "PluginLog.h"

GridSettingsPanel::GridSettingsPanel(QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::GridSettingsPanel)
{
    ui->setupUi(this);

    PluginUiApplyMutedSecondaryLabel(ui->roomHelpLabel->label());
    PluginUiApplyMutedSecondaryLabel(ui->overlayHintLabel->label());
    PluginUiApplyBoldLabel(ui->overlaySectionLabel);

    StackDoubleSpinOverThinSlider(ui->roomWidthSpin);
    StackDoubleSpinOverThinSlider(ui->roomHeightSpin);
    StackDoubleSpinOverThinSlider(ui->roomDepthSpin);
    StackDoubleSpinOverThinSlider(ui->gridScaleSpin);
    AlignGridCaptionColumn(ui->settingsLayout, /*caption_col*/ 0, /*min_floor*/ 130);
}

GridSettingsPanel::~GridSettingsPanel()
{
    delete ui;
}

void GridSettingsPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    if(!tab)
    {
        return;
    }

    host_tab_ = tab;

    ui->gridScaleSpin->setRange(0.1, 1000.0);
    ui->gridScaleSpin->setSingleStep(1.0);
    ui->gridScaleSpin->setValue(tab->grid_scale_mm);
    ui->gridScaleSpin->setSuffix(" mm/unit");
    ui->gridScaleSpin->setKeyboardTracking(false);    /* apply when typing is done, not per digit */
    ui->gridScaleSpin->setToolTip(
        "One grid unit = this many mm. Positions × scale = real size "
        "(e.g. scale 10 → 10 mm per unit).");

    ui->gridSnapCheckbox->setToolTip(
        QStringLiteral("Snap controller and effect-volume moves to grid intersections."));
    ui->rotateSnapCheckbox->setToolTip(
        QStringLiteral(
            "When on, gizmo rotate snaps to 15° steps. Hold Shift for the same snap "
            "while this is off."));
    if(tab->viewport)
    {
        ui->gridSnapCheckbox->setChecked(tab->viewport->IsGridSnapEnabled());
        ui->rotateSnapCheckbox->setChecked(tab->viewport->IsRotateSnapEnabled());
    }

    QFont selection_font = ui->selectionInfoLabel->font();
    selection_font.setBold(true);
    ui->selectionInfoLabel->setFont(selection_font);

    auto setup_room_spin = [](QDoubleSpinBox* spin, double value, const QString& tooltip) {
        spin->setRange(100.0, 50000.0);
        spin->setSingleStep(10.0);
        spin->setValue(value);
        spin->setSuffix(" mm");
        spin->setToolTip(tooltip);
    };

    setup_room_spin(ui->roomWidthSpin, tab->manual_room_width, "Left to right, in mm");
    setup_room_spin(ui->roomHeightSpin, tab->manual_room_height, "Floor to ceiling, in mm");
    setup_room_spin(ui->roomDepthSpin, tab->manual_room_depth, "Front to back, in mm");

    ui->roomGridOverlayCheckbox->setToolTip(
        "Show the room sample lattice in the 3D view. With no stack effect the dots are black; "
        "with effects they use the same volume shading as the LEDs. Brightness dims shaded dots.");

    ui->roomGuideLabelsCheckbox->setToolTip(
        "Wall, floor, ceiling, and origin hints in the 3D view. Gizmo rotate text while dragging is always shown.");
    ui->frameSelectionButton->setToolTip(
        "Re-center the orbit on the current selection, set zoom from its size, and use the default "
        "3/4 view angle (45° yaw, 30° pitch). Right-drag still orbits afterward.");
    ui->resetCameraButton->setToolTip(
        QStringLiteral("Restore default orbit distance, angle, and target (0,0,0). Shortcut: Home."));

    ui->overlayBrightSlider->setRange(0, 100);
    ui->overlayPointSlider->setRange(1, 12);
    ui->overlayStepSlider->setRange(1, 24);

    ui->overlayBrightSlider->setToolTip(
        "Display gain for overlay points only (100% matches computed LED/light levels).");
    ui->overlayPointSlider->setToolTip(
        QStringLiteral("OpenGL point size for each overlay dot (1\u201312)."));
    ui->overlayStepSlider->setToolTip(
        "Overlay sample step: sample from the room origin (0) along each axis every N grid cells, "
        "through to the far wall. Smaller N = denser preview dots; does not change room or LED layout size. "
        "Very large rooms may thin points for performance but still span the full room.");

    overlay_bright_row_ = PromoteSliderLabelInGrid(ui->settingsLayout, ui->overlayBrightSlider,
                                                     ui->overlayBrightLabel, QStringLiteral("%"));
    overlay_point_row_ = PromoteSliderLabelInGrid(ui->settingsLayout, ui->overlayPointSlider,
                                                    ui->overlayPointLabel);
    overlay_step_row_ = PromoteSliderLabelInGrid(ui->settingsLayout, ui->overlayStepSlider,
                                                   ui->overlayStepLabel);
    /* Real light: how far one LED's glow reaches into the room (only used in that mode). */
    {
        real_light_reach_caption_ = new QLabel(QStringLiteral("Light reach"), this);
        QSlider* reach_slider = new QSlider(Qt::Horizontal, this);
        reach_slider->setRange(50, 3000);
        reach_slider->setSingleStep(50);
        reach_slider->setPageStep(250);
        reach_slider->setToolTip(QStringLiteral(
            "Real light: how far each LED's light spreads into the room, in mm. A wall wash or "
            "ceiling strip wants more; a keyboard or fan wants less."));
        QLabel* reach_label = new QLabel(this);
        const int r = ui->settingsLayout->rowCount();
        ui->settingsLayout->addWidget(real_light_reach_caption_, r, 0);
        ui->settingsLayout->addWidget(reach_slider, r, 1);
        ui->settingsLayout->addWidget(reach_label, r, 2);
        real_light_reach_row_ = PromoteSliderLabelInGrid(ui->settingsLayout, reach_slider, reach_label,
                                                         QStringLiteral(" mm"));
        real_light_reach_slider_ = real_light_reach_row_ ? real_light_reach_row_->slider() : reach_slider;
    }
    /* Room exposure: how bright the room reads overall (Real light and every relay layer). */
    {
        QLabel* caption = new QLabel(QStringLiteral("Room exposure"), this);
        QSlider* slider = new QSlider(Qt::Horizontal, this);
        slider->setRange(10, 400);
        slider->setSingleStep(5);
        slider->setPageStep(25);
        slider->setToolTip(QStringLiteral(
            "How bright the room reads overall, like a camera's exposure: lower for a lamp-lit room "
            "where only bright lights show, higher for a dark gaming room where every LED glows. "
            "Used by Real light and every Emitter + relay layer. 100% = normal."));
        caption->setToolTip(slider->toolTip());
        QLabel* label = new QLabel(this);
        const int r = ui->settingsLayout->rowCount();
        ui->settingsLayout->addWidget(caption, r, 0);
        ui->settingsLayout->addWidget(slider, r, 1);
        ui->settingsLayout->addWidget(label, r, 2);
        room_exposure_row_ = PromoteSliderLabelInGrid(ui->settingsLayout, slider, label, QStringLiteral("%"));
        room_exposure_slider_ = room_exposure_row_ ? room_exposure_row_->slider() : slider;
    }
    ui->overlayModeCombo->addItem(QStringLiteral("Effect field"), (int)LEDViewport3D::OverlayEffectField);
    ui->overlayModeCombo->addItem(QStringLiteral("Real light"), (int)LEDViewport3D::OverlayRealLight);
    ui->overlayModeCombo->setToolTip(QStringLiteral(
        "Effect field: each room effect's own 3D shape, filling the room between the lights.\n"
        "Real light: the room lit by what every LED is actually showing, all effects, layers, "
        "blends, trails, triggers and Movie Sync combined, as it would look in real life."));

    overlay_bright_slider_ = overlay_bright_row_ ? overlay_bright_row_->slider() : nullptr;
    overlay_point_slider_ = overlay_point_row_ ? overlay_point_row_->slider() : nullptr;
    overlay_step_slider_ = overlay_step_row_ ? overlay_step_row_->slider() : nullptr;
    AlignGridCaptionColumn(ui->settingsLayout, /*caption_col*/ 0, /*min_floor*/ 130);

    int overlay_bright_pct = 100;
    int overlay_point_size = 3;
    int overlay_step       = 4;
    int overlay_mode       = 0;
    int real_light_reach   = 600;
    int room_exposure_pct  = 100;

    connect(ui->gridScaleSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            &GridSettingsPanel::onGridScaleChanged);

    try
    {
        nlohmann::json settings = tab->GetPluginSettings();
        bool room_guide_labels = true;
        if(settings.contains("Viewport"))
        {
            const nlohmann::json& vp = settings["Viewport"];
            room_guide_labels = vp.value("ShowRoomGuideLabels", true);
        }
        if(tab->viewport)
        {
            tab->viewport->SetShowRoomGuideLabels(room_guide_labels);
        }
        ui->roomGuideLabelsCheckbox->setChecked(room_guide_labels);

        if(settings.contains("RoomGrid"))
        {
            const nlohmann::json& rg = settings["RoomGrid"];
            bool show                = rg.value("Show", false);
            overlay_bright_pct       = (int)(rg.value("Brightness", 1.0) * 100.0);
            overlay_point_size       = (int)rg.value("PointSize", 3.0);
            overlay_step             = (int)rg.value("Step", 4);
            overlay_bright_pct       = std::max(0, std::min(100, overlay_bright_pct));
            overlay_point_size       = std::max(1, std::min(12, overlay_point_size));
            overlay_step             = std::max(1, std::min(24, overlay_step));
            overlay_mode             = rg.value("Mode", 0) == 1 ? 1 : 0;
            real_light_reach         = std::clamp((int)rg.value("RealLightReachMm", 600.0), 50, 3000);
            room_exposure_pct        = std::clamp((int)(rg.value("RoomExposure", 1.0) * 100.0 + 0.5), 10, 400);
            ui->roomGridOverlayCheckbox->setChecked(show);
            if(tab->viewport)
            {
                tab->viewport->SetShowRoomGridOverlay(show);
            }
        }
    }
    catch(const std::exception& e)
    {
        LOG_WARNING("[OpenRGB3DSpatialPlugin] Failed to restore room grid overlay settings: %s", e.what());
    }

    // Sync even when RoomGrid is absent — .ui placeholders (e.g. "35%") are not the code defaults.
    SyncEffectSliderValue(overlay_bright_slider_, overlay_bright_pct);
    SyncEffectSliderValue(overlay_point_slider_, overlay_point_size);
    SyncEffectSliderValue(overlay_step_slider_, overlay_step);
    SyncEffectSliderValue(real_light_reach_slider_, real_light_reach);
    SyncEffectSliderValue(room_exposure_slider_, room_exposure_pct);
    ui->overlayModeCombo->setCurrentIndex(overlay_mode);
    if(tab->viewport)
    {
        tab->viewport->SetRoomGridOverlayMode(overlay_mode);
        tab->viewport->SetRealLightReachMm((float)real_light_reach);
        tab->viewport->SetRoomExposure((float)room_exposure_pct / 100.0f);
        tab->viewport->SetRoomGridBrightness((float)overlay_bright_pct / 100.0f);
        tab->viewport->SetRoomGridPointSize((float)overlay_point_size);
        tab->viewport->SetRoomGridStep(overlay_step);
        /* Bake guide lattice (or effect layers) even with an empty stack. */
        if(tab->viewport->GetShowRoomGridOverlay())
        {
            tab->RefreshRoomGridOverlayPreview();
        }
    }

    connect(ui->roomGuideLabelsCheckbox, &QCheckBox::toggled, tab, &OpenRGB3DSpatialTab::roomGuideLabelsToggled);
    connect(ui->frameSelectionButton, &QPushButton::clicked, tab, &OpenRGB3DSpatialTab::frameSelectionInView);
    connect(ui->resetCameraButton, &QPushButton::clicked, tab, &OpenRGB3DSpatialTab::resetViewportCamera);
    connect(ui->roomGridOverlayCheckbox, &QCheckBox::toggled, this, &GridSettingsPanel::onRoomGridOverlayToggled);
    if(overlay_bright_slider_)
    {
        connect(overlay_bright_slider_, &QSlider::valueChanged, this, &GridSettingsPanel::onOverlayBrightChanged);
    }
    if(overlay_point_slider_)
    {
        connect(overlay_point_slider_, &QSlider::valueChanged, this, &GridSettingsPanel::onOverlayPointChanged);
    }
    if(overlay_step_slider_)
    {
        connect(overlay_step_slider_, &QSlider::valueChanged, this, &GridSettingsPanel::onOverlayStepChanged);
    }
    if(real_light_reach_slider_)
    {
        connect(real_light_reach_slider_, &QSlider::valueChanged, this, &GridSettingsPanel::onRealLightReachChanged);
    }
    if(room_exposure_slider_)
    {
        connect(room_exposure_slider_, &QSlider::valueChanged, this, &GridSettingsPanel::onRoomExposureChanged);
    }
    connect(ui->overlayModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &GridSettingsPanel::onOverlayModeChanged);
    syncOverlayModeUi();

    connect(ui->gridSnapCheckbox, &QCheckBox::toggled, tab, &OpenRGB3DSpatialTab::gridSnapToggled);
    connect(ui->rotateSnapCheckbox, &QCheckBox::toggled, tab, &OpenRGB3DSpatialTab::rotateSnapToggled);

    connect(ui->roomWidthSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            &GridSettingsPanel::onRoomWidthChanged);
    connect(ui->roomHeightSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            &GridSettingsPanel::onRoomHeightChanged);
    connect(ui->roomDepthSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            &GridSettingsPanel::onRoomDepthChanged);
}

void GridSettingsPanel::onGridScaleChanged(double value)
{
    if(!host_tab_)
    {
        return;
    }
    /* Positions are kept in grid units. Convert them so nothing moves in the real room: only the
       grid gets finer or coarser. The room, LED spacing and object sizes are in mm and follow. */
    const float old_scale = host_tab_->grid_scale_mm;
    const float new_scale = std::max(0.1f, (float)value);
    if(old_scale > 0.0f && std::fabs(old_scale - new_scale) > 1e-6f)
    {
        const float k = old_scale / new_scale;
        auto scaled = [k](const Vector3D& p) { return Vector3D{p.x * k, p.y * k, p.z * k}; };
        for(const std::unique_ptr<ControllerTransform>& t : host_tab_->controller_transforms)
        {
            if(t)
            {
                t->transform.position = scaled(t->transform.position);
            }
        }
        for(const std::unique_ptr<VirtualReferencePoint3D>& r : host_tab_->reference_points)
        {
            if(r)
            {
                r->SetPosition(scaled(r->GetPosition()));
            }
        }
        for(const std::unique_ptr<DisplayPlane3D>& d : host_tab_->display_planes)
        {
            if(d)
            {
                d->GetTransform().position = scaled(d->GetTransform().position);
            }
        }
        for(const std::unique_ptr<SceneProp3D>& s : host_tab_->scene_props_)
        {
            if(s)
            {
                s->GetTransform().position = scaled(s->GetTransform().position);
            }
        }
        for(const std::unique_ptr<EffectInstance3D>& inst : host_tab_->effect_stack)
        {
            if(inst && inst->effect && inst->effect->HasVolumeWorldOrigin())
            {
                const Vector3D o = scaled(inst->effect->GetVolumeWorldOrigin());
                inst->effect->SetVolumeWorldOrigin(o.x, o.y, o.z);
            }
        }
        if(host_tab_->viewport)
        {
            host_tab_->viewport->ScaleCameraUnits(k);
        }
    }
    host_tab_->grid_scale_mm = new_scale;
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetGridScaleMM(host_tab_->grid_scale_mm);
        host_tab_->viewport->SetRoomDimensions(host_tab_->manual_room_width, host_tab_->manual_room_depth,
                                             host_tab_->manual_room_height, true);
    }
    host_tab_->SetLayoutDirty();
    for(unsigned int i = 0; i < host_tab_->controller_transforms.size(); i++)
    {
        host_tab_->RegenerateLEDPositions(host_tab_->controller_transforms[i].get());
        ControllerLayout3D::UpdateWorldPositions(host_tab_->controller_transforms[i].get());
    }
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetControllerTransforms(&host_tab_->controller_transforms);
        host_tab_->viewport->UpdateGizmoPosition();
        host_tab_->viewport->update();
    }
    host_tab_->NotifyDisplayPlaneChanged();
    host_tab_->NotifyScenePropChanged();
    host_tab_->SyncSpatialLightingSceneForUi();
    host_tab_->RefreshRoomGridOverlayPreview();
}

void GridSettingsPanel::onRoomGridOverlayToggled(bool checked)
{
    if(!host_tab_)
    {
        return;
    }
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetShowRoomGridOverlay(checked);
    }
    /* Always refresh: ON bakes guide/effect layers; OFF clears atlas layers. */
    host_tab_->RefreshRoomGridOverlayPreview();
    host_tab_->PersistRoomGridOverlayToSettings();
}

void GridSettingsPanel::onOverlayBrightChanged(int v)
{
    if(!host_tab_)
    {
        return;
    }
    v = std::max(0, std::min(100, v));
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetRoomGridBrightness((float)v / 100.0f);
    }
    host_tab_->PersistRoomGridOverlayToSettings();
}

void GridSettingsPanel::onOverlayPointChanged(int v)
{
    if(!host_tab_)
    {
        return;
    }
    v = std::max(1, std::min(12, v));
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetRoomGridPointSize((float)v);
    }
    host_tab_->PersistRoomGridOverlayToSettings();
}

void GridSettingsPanel::onOverlayStepChanged(int v)
{
    if(!host_tab_)
    {
        return;
    }
    v = std::max(1, std::min(24, v));
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetRoomGridStep(v);
    }
    host_tab_->PersistRoomGridOverlayToSettings();
}

void GridSettingsPanel::syncOverlayModeUi()
{
    const bool real = ui->overlayModeCombo->currentIndex() == 1;
    if(real_light_reach_row_)
    {
        real_light_reach_row_->setEnabled(real);
    }
    else if(real_light_reach_slider_)
    {
        real_light_reach_slider_->setEnabled(real);
    }
    if(real_light_reach_caption_)
    {
        real_light_reach_caption_->setEnabled(real);
    }
}

void GridSettingsPanel::onOverlayModeChanged(int index)
{
    if(!host_tab_)
    {
        return;
    }
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetRoomGridOverlayMode(index == 1 ? 1 : 0);
    }
    syncOverlayModeUi();
    host_tab_->RefreshRoomGridOverlayPreview();
    host_tab_->PersistRoomGridOverlayToSettings();
}

void GridSettingsPanel::onRealLightReachChanged(int mm)
{
    if(!host_tab_)
    {
        return;
    }
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetRealLightReachMm((float)std::clamp(mm, 50, 3000));
    }
    host_tab_->PersistRoomGridOverlayToSettings();
}

void GridSettingsPanel::onRoomExposureChanged(int pct)
{
    if(!host_tab_)
    {
        return;
    }
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetRoomExposure((float)std::clamp(pct, 10, 400) / 100.0f);
    }
    host_tab_->PersistRoomGridOverlayToSettings();
}

void GridSettingsPanel::onRoomWidthChanged(double value)
{
    if(!host_tab_)
    {
        return;
    }
    host_tab_->manual_room_width = value;
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetRoomDimensions(host_tab_->manual_room_width, host_tab_->manual_room_depth,
                                             host_tab_->manual_room_height, true);
    }
    emit host_tab_->GridLayoutChanged();
    host_tab_->SetLayoutDirty();
}

void GridSettingsPanel::onRoomHeightChanged(double value)
{
    if(!host_tab_)
    {
        return;
    }
    host_tab_->manual_room_height = value;
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetRoomDimensions(host_tab_->manual_room_width, host_tab_->manual_room_depth,
                                             host_tab_->manual_room_height, true);
    }
    emit host_tab_->GridLayoutChanged();
    host_tab_->SetLayoutDirty();
}

void GridSettingsPanel::onRoomDepthChanged(double value)
{
    if(!host_tab_)
    {
        return;
    }
    host_tab_->manual_room_depth = value;
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetRoomDimensions(host_tab_->manual_room_width, host_tab_->manual_room_depth,
                                             host_tab_->manual_room_height, true);
    }
    emit host_tab_->GridLayoutChanged();
    host_tab_->SetLayoutDirty();
}

QDoubleSpinBox* GridSettingsPanel::gridScaleSpin() const { return ui->gridScaleSpin; }
QCheckBox* GridSettingsPanel::gridSnapCheckbox() const { return ui->gridSnapCheckbox; }
QCheckBox* GridSettingsPanel::rotateSnapCheckbox() const { return ui->rotateSnapCheckbox; }
QLabel* GridSettingsPanel::selectionInfoLabel() const { return ui->selectionInfoLabel; }
QDoubleSpinBox* GridSettingsPanel::roomWidthSpin() const { return ui->roomWidthSpin; }
QDoubleSpinBox* GridSettingsPanel::roomHeightSpin() const { return ui->roomHeightSpin; }
QDoubleSpinBox* GridSettingsPanel::roomDepthSpin() const { return ui->roomDepthSpin; }
QCheckBox* GridSettingsPanel::roomGridOverlayCheckbox() const { return ui->roomGridOverlayCheckbox; }
QCheckBox* GridSettingsPanel::roomGuideLabelsCheckbox() const { return ui->roomGuideLabelsCheckbox; }
