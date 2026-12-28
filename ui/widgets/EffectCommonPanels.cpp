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
#include <QPushButton>
#include <QSignalBlocker>

EffectSurfacesPanel::EffectSurfacesPanel(int surface_mask, SpatialEffect3D* host, QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::EffectSurfacesPanel)
{
    ui->setupUi(this);
    checks_ = {{ui->surfaceFloorCheck, SURF_FLOOR},
               {ui->surfaceCeilingCheck, SURF_CEIL},
               {ui->surfaceWallXmCheck, SURF_WALL_XM},
               {ui->surfaceWallXpCheck, SURF_WALL_XP},
               {ui->surfaceWallZmCheck, SURF_WALL_ZM},
               {ui->surfaceWallZpCheck, SURF_WALL_ZP}};
    showMask(surface_mask);
    const std::pair<QPushButton*, int> quick[] = {{ui->surfaceAllButton, SURF_ALL},
                                                  {ui->surfaceWallsButton, SURF_ALL & ~(SURF_FLOOR | SURF_CEIL)},
                                                  {ui->surfaceFlatButton, SURF_FLOOR | SURF_CEIL}};
    for(const std::pair<QPushButton*, int>& choice : quick)
    {
        const int mask = choice.second;
        connect(choice.first, &QPushButton::clicked, this, [this, mask]() {
            /* Tick first, so that there is always one left. */
            for(const bool on : {true, false})
            {
                for(const std::pair<QCheckBox*, int>& check : checks_)
                {
                    if(((mask & check.second) != 0) == on)
                    {
                        check.first->setChecked(on);
                    }
                }
            }
        });
    }
    if(!host)
    {
        return;
    }
    for(const std::pair<QCheckBox*, int>& check : checks_)
    {
        const int flag = check.second;
        connect(check.first, &QCheckBox::toggled, host, [host, flag](bool on) { host->SetSurfaceMaskFlag(flag, on); });
    }
}

void EffectSurfacesPanel::showMask(int surface_mask)
{
    for(const std::pair<QCheckBox*, int>& check : checks_)
    {
        const QSignalBlocker block(check.first);
        check.first->setChecked((surface_mask & check.second) != 0);
    }
}

EffectSurfacesPanel::~EffectSurfacesPanel()
{
    delete ui;
}
#include "EffectMotionPanel.h"
#include "RoomLayout.h"

#include "EffectSliderPromote.h"
#include "ui_EffectMotionPanel.h"

#include <QComboBox>
#include <QLabel>
#include <QSlider>

EffectMotionPanel::EffectMotionPanel(unsigned int speed,
                                     unsigned int brightness,
                                     unsigned int frequency,
                                     unsigned int detail,
                                     unsigned int size,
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
    ui->pathAxisCombo->addItem(QStringLiteral("Left and right"));
    ui->pathAxisCombo->addItem(QStringLiteral("Up and down"));
    ui->pathAxisCombo->addItem(QStringLiteral("Front to back"));
    ui->pathAxisCombo->setCurrentIndex(1);
    for(int mode = 0; mode < RoomLayout::kModes; ++mode)
    {
        ui->roomLayoutCombo->addItem(QString::fromLatin1(RoomLayout::Name(mode)));
    }
    ui->planeCombo->addItem(QStringLiteral("Floor"));
    ui->planeCombo->addItem(QStringLiteral("Front wall"));
    ui->planeCombo->addItem(QStringLiteral("Side wall"));
    ui->planeCombo->setCurrentIndex(1);
    ui->thicknessSlider->setValue(15);
    ui->edgeFadeSlider->setValue(0);
    ui->countSlider->setValue(12);

    speed_row_ = PromoteSliderLabelToEffectRow(ui->speedRow, ui->speedSlider, ui->speedLabel);
    brightness_row_ = PromoteSliderLabelToEffectRow(ui->brightnessRow, ui->brightnessSlider, ui->brightnessLabel);
    frequency_row_ = PromoteSliderLabelToEffectRow(ui->frequencyRow, ui->frequencySlider, ui->frequencyLabel);
    detail_row_ = PromoteSliderLabelToEffectRow(ui->detailRow, ui->detailSlider, ui->detailLabel);
    size_row_ = PromoteSliderLabelToEffectRow(ui->sizeRow, ui->sizeSlider, ui->sizeLabel);
    thickness_row_ = PromoteSliderLabelToEffectRow(ui->thicknessRow, ui->thicknessSlider, ui->thicknessLabel,
                                                    QStringLiteral("%"));
    edge_fade_row_ = PromoteSliderLabelToEffectRow(ui->edgeFadeRow, ui->edgeFadeSlider, ui->edgeFadeLabel,
                                                     QStringLiteral("%"));
    count_row_ = PromoteSliderLabelToEffectRow(ui->countRow, ui->countSlider, ui->countLabel);

    AlignCaptionLabels({ui->speedCaption, ui->brightnessCaption, ui->frequencyCaption, ui->detailCaption,
                        ui->sizeCaption, ui->thicknessCaption,
                        ui->edgeFadeCaption, ui->countCaption, ui->pathCaption, ui->planeCaption,
                        ui->roomLayoutCaption});
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
}

EffectMotionPanel::~EffectMotionPanel()
{
    delete ui;
}

QSlider* EffectMotionPanel::speedSlider() const { return speed_row_->slider(); }
QSlider* EffectMotionPanel::brightnessSlider() const { return brightness_row_->slider(); }
QSlider* EffectMotionPanel::frequencySlider() const { return frequency_row_->slider(); }
QSlider* EffectMotionPanel::detailSlider() const { return detail_row_->slider(); }
QSlider* EffectMotionPanel::sizeSlider() const { return size_row_->slider(); }
QComboBox* EffectMotionPanel::roomLayoutCombo() const { return ui->roomLayoutCombo; }
QComboBox* EffectMotionPanel::pathAxisCombo() const { return ui->pathAxisCombo; }
QComboBox* EffectMotionPanel::planeCombo() const { return ui->planeCombo; }
QSlider* EffectMotionPanel::thicknessSlider() const { return thickness_row_->slider(); }
QSlider* EffectMotionPanel::edgeFadeSlider() const { return edge_fade_row_->slider(); }
QSlider* EffectMotionPanel::countSlider() const { return count_row_->slider(); }
#include "EffectOutputPanel.h"

#include "ui_EffectOutputPanel.h"

EffectOutputPanel::EffectOutputPanel(unsigned int intensity,
                                     unsigned int sharpness,
                                     unsigned int smoothing,
                                     unsigned int sampling_resolution,
                                     unsigned int fps,
                                     QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::EffectOutputPanel)
{
    ui->setupUi(this);

    ui->intensitySlider->setValue((int)intensity);
    ui->sharpnessSlider->setValue((int)sharpness);
    ui->smoothingSlider->setValue((int)smoothing);
    ui->samplingResolutionSlider->setValue((int)sampling_resolution);
    ui->fpsSlider->setValue((int)fps);

    intensity_row_ = PromoteSliderLabelToEffectRow(ui->intensityRow, ui->intensitySlider, ui->intensityLabel);
    sharpness_row_ = PromoteSliderLabelToEffectRow(ui->sharpnessRow, ui->sharpnessSlider, ui->sharpnessLabel);
    smoothing_row_ = PromoteSliderLabelToEffectRow(ui->smoothingRow, ui->smoothingSlider, ui->smoothingLabel);
    sampling_row_ = PromoteSliderLabelToEffectRow(ui->samplingRow, ui->samplingResolutionSlider,
                                                    ui->samplingResolutionLabel);
    fps_row_ = PromoteSliderLabelToEffectRow(ui->fpsRow, ui->fpsSlider, ui->fpsLabel);

    AlignCaptionLabels(
        {ui->intensityCaption, ui->sharpnessCaption, ui->smoothingCaption, ui->samplingCaption,
         ui->fpsCaption});
}

EffectOutputPanel::~EffectOutputPanel()
{
    delete ui;
}

QSlider* EffectOutputPanel::intensitySlider() const { return intensity_row_->slider(); }
QSlider* EffectOutputPanel::sharpnessSlider() const { return sharpness_row_->slider(); }
QSlider* EffectOutputPanel::smoothingSlider() const { return smoothing_row_->slider(); }
QSlider* EffectOutputPanel::samplingResolutionSlider() const { return sampling_row_->slider(); }
QSlider* EffectOutputPanel::fpsSlider() const { return fps_row_->slider(); }

#include "EffectColorPanel.h"

#include "ui_EffectColorPanel.h"

#include <QFont>
#include <QPushButton>
#include <algorithm>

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
    AlignCaptionLabels({ui->sourceCaption});
    ui->styleCaption->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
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
QPushButton* EffectColorPanel::addColorButton() const { return ui->addColorButton; }
QPushButton* EffectColorPanel::removeColorButton() const { return ui->removeColorButton; }
