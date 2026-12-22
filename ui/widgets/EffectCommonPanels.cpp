// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectControlsRoot.h"

#include <QSizePolicy>
#include <QVBoxLayout>

EffectControlsRoot::EffectControlsRoot(QWidget* parent)
    : QWidget(parent)
    , main_layout_(new QVBoxLayout(this))
{
    main_layout_->setContentsMargins(0, 0, 0, 0);
    main_layout_->setSpacing(2);
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
}

EffectControlsRoot::~EffectControlsRoot() = default;

QVBoxLayout* EffectControlsRoot::mainLayout() const
{
    return main_layout_;
}
#include "EffectSurfacesPanel.h"

#include "SpatialEffect3D.h"
#include "SpatialEffectTypes.h"
#include "ui_EffectSurfacesPanel.h"

#include <QCheckBox>

EffectSurfacesPanel::EffectSurfacesPanel(int surface_mask, SpatialEffect3D* host, QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::EffectSurfacesPanel)
{
    ui->setupUi(this);

    if(!host)
    {
        return;
    }

    ui->surfaceFloorCheck->setChecked((surface_mask & SURF_FLOOR) != 0);
    connect(ui->surfaceFloorCheck, &QCheckBox::toggled, host, [host](bool on) { host->SetSurfaceMaskFlag(SURF_FLOOR, on); });

    ui->surfaceCeilingCheck->setChecked((surface_mask & SURF_CEIL) != 0);
    connect(ui->surfaceCeilingCheck, &QCheckBox::toggled, host, [host](bool on) { host->SetSurfaceMaskFlag(SURF_CEIL, on); });

    ui->surfaceWallXmCheck->setChecked((surface_mask & SURF_WALL_XM) != 0);
    connect(ui->surfaceWallXmCheck, &QCheckBox::toggled, host, [host](bool on) { host->SetSurfaceMaskFlag(SURF_WALL_XM, on); });

    ui->surfaceWallXpCheck->setChecked((surface_mask & SURF_WALL_XP) != 0);
    connect(ui->surfaceWallXpCheck, &QCheckBox::toggled, host, [host](bool on) { host->SetSurfaceMaskFlag(SURF_WALL_XP, on); });

    ui->surfaceWallZmCheck->setChecked((surface_mask & SURF_WALL_ZM) != 0);
    connect(ui->surfaceWallZmCheck, &QCheckBox::toggled, host, [host](bool on) { host->SetSurfaceMaskFlag(SURF_WALL_ZM, on); });

    ui->surfaceWallZpCheck->setChecked((surface_mask & SURF_WALL_ZP) != 0);
    connect(ui->surfaceWallZpCheck, &QCheckBox::toggled, host, [host](bool on) { host->SetSurfaceMaskFlag(SURF_WALL_ZP, on); });
}

EffectSurfacesPanel::~EffectSurfacesPanel()
{
    delete ui;
}
#include "EffectMotionPanel.h"

#include "EffectSliderPromote.h"
#include "ui_EffectMotionPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QSizePolicy>
#include <QSlider>

EffectMotionPanel::EffectMotionPanel(unsigned int speed,
                                     unsigned int brightness,
                                     unsigned int frequency,
                                     unsigned int detail,
                                     unsigned int size,
                                     unsigned int fps,
                                     QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::EffectMotionPanel)
{
    ui->setupUi(this);

    ui->speedSlider->setValue((int)speed);
    ui->brightnessSlider->setValue((int)brightness);
    ui->frequencySlider->setValue((int)frequency);
    ui->detailSlider->setValue((int)detail);
    ui->sizeSlider->setValue((int)size);
    ui->fpsSlider->setValue((int)fps);
    ui->pathAxisCombo->addItem(QStringLiteral("X (left/right)"));
    ui->pathAxisCombo->addItem(QStringLiteral("Y (up/down)"));
    ui->pathAxisCombo->addItem(QStringLiteral("Z (depth)"));
    ui->pathAxisCombo->setCurrentIndex(1);
    ui->planeCombo->addItem(QStringLiteral("Floor (X\u2013Z)"));
    ui->planeCombo->addItem(QStringLiteral("Front wall (X\u2013Y)"));
    ui->planeCombo->addItem(QStringLiteral("Side wall (Z\u2013Y)"));
    ui->planeCombo->setCurrentIndex(1);
    ui->thicknessSlider->setValue(15);
    ui->edgeFadeSlider->setValue(0);
    ui->countSlider->setValue(12);

    speed_row_ = PromoteSliderLabelToEffectRow(ui->speedRow, ui->speedSlider, ui->speedLabel);
    brightness_row_ = PromoteSliderLabelToEffectRow(ui->brightnessRow, ui->brightnessSlider, ui->brightnessLabel);
    frequency_row_ = PromoteSliderLabelToEffectRow(ui->frequencyRow, ui->frequencySlider, ui->frequencyLabel);
    detail_row_ = PromoteSliderLabelToEffectRow(ui->detailRow, ui->detailSlider, ui->detailLabel);
    size_row_ = PromoteSliderLabelToEffectRow(ui->sizeRow, ui->sizeSlider, ui->sizeLabel);
    fps_row_ = PromoteSliderLabelToEffectRow(ui->fpsRow, ui->fpsSlider, ui->fpsLabel);
    thickness_row_ = PromoteSliderLabelToEffectRow(ui->thicknessRow, ui->thicknessSlider, ui->thicknessLabel,
                                                    QStringLiteral("%"));
    edge_fade_row_ = PromoteSliderLabelToEffectRow(ui->edgeFadeRow, ui->edgeFadeSlider, ui->edgeFadeLabel,
                                                     QStringLiteral("%"));
    count_row_ = PromoteSliderLabelToEffectRow(ui->countRow, ui->countSlider, ui->countLabel);

    AlignCaptionLabels({ui->speedCaption, ui->brightnessCaption, ui->frequencyCaption, ui->detailCaption,
                        ui->sizeCaption, ui->fpsCaption, ui->thicknessCaption,
                        ui->edgeFadeCaption, ui->countCaption, ui->pathCaption, ui->planeCaption},
                       96);
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
}

EffectMotionPanel::~EffectMotionPanel()
{
    delete ui;
}

QSlider* EffectMotionPanel::speedSlider() const { return speed_row_ ? speed_row_->slider() : nullptr; }
QLabel* EffectMotionPanel::speedLabel() const { return speed_row_ ? speed_row_->valueLabel() : nullptr; }
QSlider* EffectMotionPanel::brightnessSlider() const { return brightness_row_ ? brightness_row_->slider() : nullptr; }
QLabel* EffectMotionPanel::brightnessLabel() const { return brightness_row_ ? brightness_row_->valueLabel() : nullptr; }
QSlider* EffectMotionPanel::frequencySlider() const { return frequency_row_ ? frequency_row_->slider() : nullptr; }
QLabel* EffectMotionPanel::frequencyLabel() const { return frequency_row_ ? frequency_row_->valueLabel() : nullptr; }
QSlider* EffectMotionPanel::detailSlider() const { return detail_row_ ? detail_row_->slider() : nullptr; }
QLabel* EffectMotionPanel::detailLabel() const { return detail_row_ ? detail_row_->valueLabel() : nullptr; }
QSlider* EffectMotionPanel::sizeSlider() const { return size_row_ ? size_row_->slider() : nullptr; }
QLabel* EffectMotionPanel::sizeLabel() const { return size_row_ ? size_row_->valueLabel() : nullptr; }
QSlider* EffectMotionPanel::fpsSlider() const { return fps_row_ ? fps_row_->slider() : nullptr; }
QLabel* EffectMotionPanel::fpsLabel() const { return fps_row_ ? fps_row_->valueLabel() : nullptr; }
QComboBox* EffectMotionPanel::pathAxisCombo() const { return ui->pathAxisCombo; }
QComboBox* EffectMotionPanel::planeCombo() const { return ui->planeCombo; }
QSlider* EffectMotionPanel::thicknessSlider() const { return thickness_row_ ? thickness_row_->slider() : nullptr; }
QLabel* EffectMotionPanel::thicknessLabel() const { return thickness_row_ ? thickness_row_->valueLabel() : nullptr; }
QSlider* EffectMotionPanel::edgeFadeSlider() const { return edge_fade_row_ ? edge_fade_row_->slider() : nullptr; }
QLabel* EffectMotionPanel::edgeFadeLabel() const { return edge_fade_row_ ? edge_fade_row_->valueLabel() : nullptr; }
QSlider* EffectMotionPanel::countSlider() const { return count_row_ ? count_row_->slider() : nullptr; }
QLabel* EffectMotionPanel::countLabel() const { return count_row_ ? count_row_->valueLabel() : nullptr; }
#include "EffectOutputPanel.h"

#include "EffectSliderPromote.h"
#include "ui_EffectOutputPanel.h"

#include <QLabel>
#include <QSlider>

EffectOutputPanel::EffectOutputPanel(unsigned int intensity,
                                     unsigned int sharpness,
                                     unsigned int smoothing,
                                     unsigned int sampling_resolution,
                                     QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::EffectOutputPanel)
{
    ui->setupUi(this);

    ui->intensitySlider->setValue((int)intensity);
    ui->sharpnessSlider->setValue((int)sharpness);
    ui->smoothingSlider->setValue((int)smoothing);
    ui->samplingResolutionSlider->setValue((int)sampling_resolution);

    intensity_row_ = PromoteSliderLabelToEffectRow(ui->intensityRow, ui->intensitySlider, ui->intensityLabel);
    sharpness_row_ = PromoteSliderLabelToEffectRow(ui->sharpnessRow, ui->sharpnessSlider, ui->sharpnessLabel);
    smoothing_row_ = PromoteSliderLabelToEffectRow(ui->smoothingRow, ui->smoothingSlider, ui->smoothingLabel);
    sampling_row_ = PromoteSliderLabelToEffectRow(ui->samplingRow, ui->samplingResolutionSlider,
                                                    ui->samplingResolutionLabel);

    AlignCaptionLabels(
        {ui->intensityCaption, ui->sharpnessCaption, ui->smoothingCaption, ui->samplingCaption}, 110);
}

EffectOutputPanel::~EffectOutputPanel()
{
    delete ui;
}

QSlider* EffectOutputPanel::intensitySlider() const { return intensity_row_ ? intensity_row_->slider() : nullptr; }
QLabel* EffectOutputPanel::intensityLabel() const { return intensity_row_ ? intensity_row_->valueLabel() : nullptr; }
QSlider* EffectOutputPanel::sharpnessSlider() const { return sharpness_row_ ? sharpness_row_->slider() : nullptr; }
QLabel* EffectOutputPanel::sharpnessLabel() const { return sharpness_row_ ? sharpness_row_->valueLabel() : nullptr; }
QSlider* EffectOutputPanel::smoothingSlider() const { return smoothing_row_ ? smoothing_row_->slider() : nullptr; }
QLabel* EffectOutputPanel::smoothingLabel() const { return smoothing_row_ ? smoothing_row_->valueLabel() : nullptr; }
QSlider* EffectOutputPanel::samplingResolutionSlider() const
{
    return sampling_row_ ? sampling_row_->slider() : nullptr;
}
QLabel* EffectOutputPanel::samplingResolutionLabel() const
{
    return sampling_row_ ? sampling_row_->valueLabel() : nullptr;
}
#include "EffectColorPanel.h"

#include "EffectSliderPromote.h"
#include "ui_EffectColorPanel.h"

#include <QComboBox>
#include <QFont>
#include <QLabel>
#include <QPushButton>
#include <algorithm>

EffectColorPanel::EffectColorPanel(bool rainbow_mode, QWidget* parent)
    : EffectColorPanel(rainbow_mode ? 2 : 1, 1, parent)
{
}

EffectColorPanel::EffectColorPanel(int color_source, int material_rich, QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::EffectColorPanel)
{
    ui->setupUi(this);
    if(ui->colourSectionCaption)
    {
        QFont heading = ui->colourSectionCaption->font();
        heading.setBold(true);
        ui->colourSectionCaption->setFont(heading);
    }
    AlignCaptionLabels({ui->sourceCaption, ui->styleCaption}, 48);
    initCombos(color_source, material_rich);
}

void EffectColorPanel::initCombos(int color_source, int material_rich)
{
    if(ui->sourceCombo)
    {
        ui->sourceCombo->setCurrentIndex(std::clamp(color_source, 0, 2));
    }
    if(ui->styleCombo)
    {
        /* Flat = 0, Rich = 1 — combo index matches material_rich. */
        ui->styleCombo->setCurrentIndex(material_rich != 0 ? 1 : 0);
    }
}

EffectColorPanel::~EffectColorPanel()
{
    delete ui;
}

QComboBox* EffectColorPanel::sourceCombo() const { return ui->sourceCombo; }
QComboBox* EffectColorPanel::styleCombo() const { return ui->styleCombo; }
QPushButton* EffectColorPanel::resetLookButton() const { return ui->resetLookButton; }
QVBoxLayout* EffectColorPanel::tintHostLayout() const { return ui->tintHostLayout; }
QWidget* EffectColorPanel::colourBlockWidget() const { return ui->colourBlockWidget; }
QLabel* EffectColorPanel::colourSectionCaption() const { return ui->colourSectionCaption; }
QWidget* EffectColorPanel::colorButtonsWidget() const { return ui->colorButtonsWidget; }
QHBoxLayout* EffectColorPanel::colorButtonsLayout() const { return ui->colorButtonsLayout; }
QWidget* EffectColorPanel::huePaletteWidget() const { return ui->huePaletteWidget; }
QHBoxLayout* EffectColorPanel::huePaletteLayout() const { return ui->huePaletteLayout; }
QLabel* EffectColorPanel::huePaletteCaption() const { return ui->huePaletteCaption; }
QWidget* EffectColorPanel::patternHostWidget() const { return ui->patternHostWidget; }
QVBoxLayout* EffectColorPanel::patternHostLayout() const { return ui->patternHostLayout; }
QPushButton* EffectColorPanel::addColorButton() const { return ui->addColorButton; }
QPushButton* EffectColorPanel::removeColorButton() const { return ui->removeColorButton; }
