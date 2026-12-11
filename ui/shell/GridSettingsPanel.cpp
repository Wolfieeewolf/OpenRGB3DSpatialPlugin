// SPDX-License-Identifier: GPL-2.0-or-later

#include "GridSettingsPanel.h"
#include "OpenRGB3DSpatialTab.h"
#include "ViewportOverlay.h"
#include "PluginUiUtils.h"
#include "ControllerLayout3D.h"
#include "EffectSliderPromote.h"
#include "ui_GridSettingsPanel.h"

#include <QComboBox>
#include <QEvent>
#include <QDialog>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QLineEdit>
#include <QCheckBox>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>
#include "PluginTheme.h"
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
    setupRoomPicker();

    ui->gridScaleSpin->setRange(1.0, 1000.0);
    ui->gridScaleSpin->setSingleStep(5.0);
    ui->gridScaleSpin->setValue(tab->grid_line_mm);
    ui->gridScaleSpin->setSuffix(" mm");
    ui->gridScaleSpin->setKeyboardTracking(false);    /* apply when typing is done, not per digit */
    ui->gridScaleSpin->setToolTip(
        "Distance between floor grid lines, and the step Snap move to grid uses. "
        "Only the grid changes: the room, devices and the gizmo keep their size.");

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
    ui->showToolStripCheckbox->setToolTip(tr("Move, turn, size, skew, free move and grid snap buttons at the top left of the 3D view."));
    ui->showViewButtonsCheckbox->setToolTip(tr("Frame selection, reset view and the keys card at the top right of the 3D view."));
    ui->showMouseHintCheckbox->setToolTip(tr("One line about orbit, pan and zoom at the bottom of the 3D view."));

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
        bool show_tools = true;
        bool show_view_buttons = true;
        bool show_hint = true;
        if(settings.contains("Viewport"))
        {
            const nlohmann::json& vp = settings["Viewport"];
            room_guide_labels = vp.value("ShowRoomGuideLabels", true);
            show_tools = vp.value("ShowToolStrip", true);
            show_view_buttons = vp.value("ShowViewButtons", true);
            show_hint = vp.value("ShowMouseHint", true);
        }
        ui->showToolStripCheckbox->setChecked(show_tools);
        ui->showViewButtonsCheckbox->setChecked(show_view_buttons);
        ui->showMouseHintCheckbox->setChecked(show_hint);
        if(ViewportOverlay* overlay = tab->viewport_overlay_)
        {
            overlay->setToolStripVisible(show_tools);
            overlay->setViewButtonsVisible(show_view_buttons);
            overlay->setHintVisible(show_hint);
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
    auto overlay_switch = [tab](QCheckBox* box, void (ViewportOverlay::*set)(bool)) {
        connect(box, &QCheckBox::toggled, tab, [tab, set](bool on) {
            if(tab->viewport_overlay_)
            {
                (tab->viewport_overlay_->*set)(on);
            }
            tab->SavePluginUiSettings();
        });
    };
    overlay_switch(ui->showToolStripCheckbox, &ViewportOverlay::setToolStripVisible);
    overlay_switch(ui->showViewButtonsCheckbox, &ViewportOverlay::setViewButtonsVisible);
    overlay_switch(ui->showMouseHintCheckbox, &ViewportOverlay::setHintVisible);
    if(tab->viewport)
    {
        /* Q and the tool strip's magnet turn snap on or off too. */
        connect(tab->viewport, &LEDViewport3D::GridSnapChanged, ui->gridSnapCheckbox, &QCheckBox::setChecked);
    }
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
    /* Grid spacing only changes the floor grid lines and the move-snap step; nothing moves. */
    if(!host_tab_)
    {
        return;
    }
    host_tab_->grid_line_mm = std::max(0.1f, (float)value);
    if(host_tab_->viewport)
    {
        host_tab_->viewport->SetGridLineSpacingMM(host_tab_->grid_line_mm);
    }
    host_tab_->SetLayoutDirty();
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

void GridSettingsPanel::setupRoomPicker()
{
    if(room_combo_ || !host_tab_)
    {
        return;
    }
    room_combo_ = new QComboBox(this);
    room_combo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    room_combo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    room_combo_->setMinimumContentsLength(6);
    room_combo_->setToolTip(tr("The room this OpenRGB profile uses. Profiles that use the same room share "
                               "its layout, so editing it updates all of them. Save the profile to keep a change of room."));
    room_add_button_ = new QToolButton(this);
    room_add_button_->setAutoRaise(true);
    room_add_button_->setFixedSize(28, 28);
    room_add_button_->setToolTip(tr("New room: with the setup wizard, a copy of a layout, or by hand"));
    room_remove_button_ = new QToolButton(this);
    room_remove_button_->setAutoRaise(true);
    room_remove_button_->setFixedSize(28, 28);
    room_remove_button_->setToolTip(tr("Delete this room (profiles using it keep their own copy)"));
    ui->roomPickerRow->addWidget(room_combo_, 1);
    ui->roomPickerRow->addWidget(room_add_button_);
    ui->roomPickerRow->addWidget(room_remove_button_);
    QPushButton* wizard_button = new QPushButton(tr("Wizard..."), this);
    wizard_button->setToolTip(tr("Measure this room, where you sit, your screens, devices and strips, step by step"));
    ui->roomPickerRow->addWidget(wizard_button);
    connect(wizard_button, &QPushButton::clicked, host_tab_, &OpenRGB3DSpatialTab::OpenSetupWizard);
    updateRoomIcons();

    connect(room_combo_, QOverload<int>::of(&QComboBox::activated), this, &GridSettingsPanel::onRoomPicked);
    connect(room_add_button_, &QToolButton::clicked, this, &GridSettingsPanel::onAddRoom);
    connect(room_remove_button_, &QToolButton::clicked, this, &GridSettingsPanel::onRemoveRoom);
    host_tab_->on_rooms_changed = [this]() { refreshRoomPicker(); };
    refreshRoomPicker();
}

void GridSettingsPanel::updateRoomIcons()
{
    if(room_add_button_)
    {
        room_add_button_->setIcon(PluginTheme::MakeIcon(PluginTheme::Icon::Add, palette(), 16));
        room_remove_button_->setIcon(PluginTheme::MakeIcon(PluginTheme::Icon::Remove, palette(), 16));
    }
}

void GridSettingsPanel::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if(event->type() == QEvent::PaletteChange)
    {
        updateRoomIcons();
    }
}

void GridSettingsPanel::refreshRoomPicker()
{
    if(!room_combo_ || !host_tab_)
    {
        return;
    }
    const QSignalBlocker block(room_combo_);
    room_combo_->clear();
    const std::string& current = host_tab_->CurrentRoom();
    if(current.empty())
    {
        room_combo_->addItem(tr("This profile's own layout"), QString());
    }
    for(const std::string& name : host_tab_->ListRooms())
    {
        room_combo_->addItem(QString::fromStdString(name), QString::fromStdString(name));
    }
    const int index = room_combo_->findData(QString::fromStdString(current));
    room_combo_->setCurrentIndex(index >= 0 ? index : 0);
    room_remove_button_->setEnabled(!current.empty());
}

void GridSettingsPanel::onRoomPicked(int index)
{
    if(!host_tab_ || index < 0)
    {
        return;
    }
    const std::string name = room_combo_->itemData(index).toString().toStdString();
    if(name.empty() || name == host_tab_->CurrentRoom())
    {
        return;
    }
    if(host_tab_->layout_dirty)
    {
        const QMessageBox::StandardButton answer = QMessageBox::question(
            this, tr("Switch room"),
            tr("This layout has unsaved changes. Switching to \"%1\" replaces the scene with that room.\n\n"
               "Switch anyway?").arg(QString::fromStdString(name)),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if(answer != QMessageBox::Yes)
        {
            refreshRoomPicker();
            return;
        }
    }
    if(!host_tab_->SwitchToRoom(name))
    {
        QMessageBox::warning(this, tr("Switch room"), tr("Could not load the room \"%1\".").arg(QString::fromStdString(name)));
    }
    refreshRoomPicker();
}

/* New room: first pick how (wizard, copy a layout, or set it up by hand), then a second page
   asks for the name, and for a copy which layout and what to take from it. */
void GridSettingsPanel::onAddRoom()
{
    if(!host_tab_)
    {
        return;
    }
    const std::vector<std::string> rooms = host_tab_->ListRooms();
    const auto exists = [&rooms](const QString& name) {
        return std::find(rooms.begin(), rooms.end(), name.toStdString()) != rooms.end();
    };
    QString suggestion = QString::fromLatin1(OpenRGB3DSpatialTab::DefaultRoomName());
    for(int n = 2; exists(suggestion); n++)
    {
        suggestion = tr("Room %1").arg(n);
    }

    /* Layouts to copy: the saved rooms, plus this scene when it is not saved as a room. */
    QStringList sources;
    if(host_tab_->CurrentRoom().empty() && host_tab_->LayoutHasItems())
    {
        sources << tr("This layout");
    }
    for(const std::string& room : rooms)
    {
        sources << QString::fromStdString(room);
    }

    enum Way { WIZARD, COPY, MANUAL };
    int way = WIZARD;

    QDialog dialog(this);
    dialog.setWindowTitle(tr("New room"));
    QVBoxLayout* layout = new QVBoxLayout(&dialog);
    QStackedWidget* pages = new QStackedWidget(&dialog);
    layout->addWidget(pages);

    /* Page 1: how to start. */
    QWidget* choose = new QWidget(pages);
    QVBoxLayout* choose_v = new QVBoxLayout(choose);
    choose_v->setContentsMargins(0, 0, 0, 0);
    struct Choice { int way; QString title; QString text; };
    const std::vector<Choice> choices = {
        {WIZARD, tr("Use the setup wizard"),
         tr("Measure the room, where you sit, your screens, devices and strips step by step.")},
        {COPY, tr("Copy a layout"), tr("Start from a room you already have, all of it or just some parts.")},
        {MANUAL, tr("Set it up by hand"), tr("A plain 3 x 3 m room with nothing in it; place everything yourself.")},
    };

    /* Page 2: name, and for a copy which layout and what to take. */
    QWidget* details = new QWidget(pages);
    QVBoxLayout* details_v = new QVBoxLayout(details);
    details_v->setContentsMargins(0, 0, 0, 0);
    QLabel* details_title = new QLabel(details);
    QFont title_font = details_title->font();
    title_font.setBold(true);
    details_title->setFont(title_font);
    details_v->addWidget(details_title);
    QFormLayout* form = new QFormLayout();
    QComboBox* source_combo = new QComboBox(details);
    source_combo->addItems(sources);
    QLabel* source_label = new QLabel(tr("Copy from:"), details);
    form->addRow(source_label, source_combo);
    QLineEdit* name_edit = new QLineEdit(suggestion, details);
    form->addRow(tr("Name:"), name_edit);
    details_v->addLayout(form);
    QWidget* parts = new QWidget(details);
    QVBoxLayout* parts_v = new QVBoxLayout(parts);
    parts_v->setContentsMargins(0, 0, 0, 0);
    parts_v->addWidget(new QLabel(tr("What to copy:"), parts));
    std::vector<std::pair<QCheckBox*, int>> part_boxes;
    const std::pair<QString, int> part_list[] = {
        {tr("Room size and grid"), OpenRGB3DSpatialTab::ROOM_COPY_SIZE},
        {tr("Where you sit and other reference points"), OpenRGB3DSpatialTab::ROOM_COPY_MARKERS},
        {tr("Screens"), OpenRGB3DSpatialTab::ROOM_COPY_SCREENS},
        {tr("Devices, strips and zones"), OpenRGB3DSpatialTab::ROOM_COPY_DEVICES},
        {tr("Props"), OpenRGB3DSpatialTab::ROOM_COPY_PROPS},
    };
    for(const std::pair<QString, int>& part : part_list)
    {
        QCheckBox* box = new QCheckBox(part.first, parts);
        box->setChecked(true);
        parts_v->addWidget(box);
        part_boxes.push_back({box, part.second});
    }
    details_v->addWidget(parts);
    QLabel* name_error = new QLabel(details);
    name_error->setWordWrap(true);
    name_error->hide();
    details_v->addWidget(name_error);
    details_v->addStretch(1);

    /* Back, then the step forward, then Cancel, in that order on every platform. */
    QHBoxLayout* buttons = new QHBoxLayout();
    QPushButton* back = new QPushButton(tr("Back"), &dialog);
    QPushButton* go = new QPushButton(tr("Create"), &dialog);
    QPushButton* cancel = new QPushButton(tr("Cancel"), &dialog);
    go->setDefault(true);
    buttons->addStretch(1);
    buttons->addWidget(back);
    buttons->addWidget(go);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);
    connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);

    auto show_details = [&](int chosen) {
        way = chosen;
        details_title->setText(choices[chosen].title);
        const bool copy = chosen == COPY;
        source_label->setVisible(copy && sources.size() > 1);
        source_combo->setVisible(copy && sources.size() > 1);
        parts->setVisible(copy);
        go->setText(chosen == WIZARD ? tr("Start wizard") : tr("Create"));
        name_error->hide();
        name_error->setProperty("warnedDirty", false);
        pages->setCurrentWidget(details);
        back->show();
        go->show();
        name_edit->setFocus();
        name_edit->selectAll();
    };
    for(const Choice& choice : choices)
    {
        if(choice.way == COPY && sources.isEmpty())
        {
            continue;
        }
        QPushButton* button = new QPushButton(choice.title, choose);
        QFont bold = button->font();
        bold.setBold(true);
        button->setFont(bold);
        button->setMinimumHeight(36);
        QLabel* text = new QLabel(choice.text, choose);
        text->setWordWrap(true);
        PluginUiApplyMutedSecondaryLabel(text);
        choose_v->addWidget(button);
        choose_v->addWidget(text);
        choose_v->addSpacing(6);
        const int chosen = choice.way;
        connect(button, &QPushButton::clicked, &dialog, [&show_details, chosen]() { show_details(chosen); });
    }
    choose_v->addStretch(1);
    pages->addWidget(choose);
    pages->addWidget(details);
    pages->setCurrentWidget(choose);
    back->hide();
    go->hide();
    connect(back, &QPushButton::clicked, &dialog, [&]() {
        pages->setCurrentWidget(choose);
        back->hide();
        go->hide();
    });

    connect(go, &QPushButton::clicked, &dialog, [&]() {
        const QString name = name_edit->text().trimmed();
        /* Copying the room on screen carries its unsaved changes along, so no warning then. */
        const bool keeps_scene = way == COPY
            && ((source_combo->currentIndex() == 0 && sources.first() == tr("This layout"))
                || source_combo->currentText().toStdString() == host_tab_->CurrentRoom());
        QString error;
        if(name.isEmpty())
        {
            error = tr("Type a name for the room.");
        }
        else if(exists(name))
        {
            error = tr("A room named \"%1\" already exists.").arg(name);
        }
        else if(host_tab_->layout_dirty && !keeps_scene && !name_error->property("warnedDirty").toBool())
        {
            name_error->setProperty("warnedDirty", true);
            error = tr("This layout has unsaved changes; the new room replaces the scene. Press %1 again to continue.")
                        .arg(go->text());
        }
        if(!error.isEmpty())
        {
            name_error->setText(error);
            name_error->show();
            name_edit->setFocus();
            return;
        }
        dialog.accept();
    });
    PluginUiCenterOverParent(&dialog);
    if(dialog.exec() != QDialog::Accepted)
    {
        return;
    }

    const std::string name = name_edit->text().trimmed().toStdString();
    bool saved = true;
    if(way == WIZARD)
    {
        /* The wizard makes the room when Finish is pressed; Cancel there leaves no room behind. */
        host_tab_->OpenSetupWizardForNewRoom(name);
    }
    else if(way == COPY)
    {
        int copy_parts = 0;
        for(const std::pair<QCheckBox*, int>& part : part_boxes)
        {
            copy_parts |= part.first->isChecked() ? part.second : 0;
        }
        const bool this_layout = sources.first() == tr("This layout") && source_combo->currentIndex() == 0;
        const std::string source = this_layout ? std::string() : source_combo->currentText().toStdString();
        saved = host_tab_->CopyRoom(source, name, copy_parts);
    }
    else
    {
        saved = host_tab_->StartEmptyRoom(name);
    }
    if(!saved)
    {
        QMessageBox::warning(this, tr("New room"), tr("Could not save the room \"%1\".").arg(QString::fromStdString(name)));
    }
}

void GridSettingsPanel::onRemoveRoom()
{
    if(!host_tab_ || host_tab_->CurrentRoom().empty())
    {
        return;
    }
    const QString name = QString::fromStdString(host_tab_->CurrentRoom());
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, tr("Delete room"),
        tr("Delete the room \"%1\"? This can't be undone.\n\n"
           "The scene stays as it is, and profiles that used this room keep their own copy of it.").arg(name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if(answer != QMessageBox::Yes)
    {
        return;
    }
    host_tab_->DeleteRoom(name.toStdString());
    host_tab_->current_room_.clear();
    host_tab_->SetLayoutDirty();
    refreshRoomPicker();
}
