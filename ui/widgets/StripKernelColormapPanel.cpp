// SPDX-License-Identifier: GPL-2.0-or-later

#include "StripKernelColormapPanel.h"
#include "StripPatternSurface.h"
#include "SpatialPatternKernels/SpatialPatternKernels.h"
#include "EffectSliderPromote.h"
#include "ui_StripKernelColormapPanel.h"

#include <QComboBox>
#include <QSignalBlocker>
#include <QSlider>

#include <algorithm>
#include <cmath>

const char* StripKernelColormapPanel::UnfoldLabel(int m)
{
    switch(m)
    {
    case 0: return "Left to right";
    case 1: return "Floor to ceiling";
    case 2: return "Front to back";
    case 3: return "Across the floor, at an angle";
    case 4: return "Round the middle";
    case 5: return "Corner to corner";
    case 6: return "Out from the middle";
    case 7: return "The same everywhere";
    case 8: return "Standing still, at an angle";
    case 9: return "Around the walls";
    default: return "Left to right";
    }
}

StripKernelColormapPanel::StripKernelColormapPanel(QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::StripKernelColormapPanel)
{
    ui->setupUi(this);

    repeats_row_ = PromoteSliderLabelInGrid(ui->secondaryGrid, ui->repeatsSlider, ui->repeatsLabel);
    dir_row_ = PromoteSliderLabelInGrid(ui->secondaryGrid, ui->dirSlider, ui->dirLabel,
                                         QString(QChar(0x00B0)));
    AlignHBoxRowCaptions({ui->surfaceLookRow});
    ui->secondaryGrid->setHorizontalSpacing(kCaptionGap);
    AlignGridCaptionColumn(ui->secondaryGrid);

    populateCombos();

    connect(ui->sourceCombo, &QComboBox::currentIndexChanged, this,
            &StripKernelColormapPanel::onLayoutChanged);
    connect(ui->kernelCombo, &QComboBox::currentIndexChanged, this,
            &StripKernelColormapPanel::colormapChanged);
    connect(ui->colorFromCombo, &QComboBox::currentIndexChanged, this,
            &StripKernelColormapPanel::onLayoutChanged);
    ui->unfoldCombo->setAccessibleName(tr("Which way the pattern runs"));
    connect(ui->unfoldCombo, &QComboBox::currentIndexChanged, this,
            &StripKernelColormapPanel::onLayoutChanged);
    connect(repeats_row_->slider(), &QSlider::valueChanged, this, &StripKernelColormapPanel::colormapChanged);
    connect(dir_row_->slider(), &QSlider::valueChanged, this, &StripKernelColormapPanel::colormapChanged);

    ui->hintLabel->setForegroundRole(QPalette::PlaceholderText);
    refreshSecondaryEnabled();
}

StripKernelColormapPanel::~StripKernelColormapPanel()
{
    delete ui;
}

void StripKernelColormapPanel::populateCombos()
{
    ui->sourceCombo->addItem(QStringLiteral("Plain colours"));
    ui->sourceCombo->addItem(QStringLiteral("Moving pattern"));
    ui->sourceCombo->setItemData(
        0, QStringLiteral("The effect in its colours."), Qt::ToolTipRole);
    ui->sourceCombo->setItemData(
        1,
        QStringLiteral("The effect keeps its shape; a pattern moves through it."),
        Qt::ToolTipRole);

    ui->colorFromCombo->addItem(QStringLiteral("The pattern's own"));
    ui->colorFromCombo->addItem(QStringLiteral("From Colours below"));
    ui->colorFromCombo->setItemData(
        0, QStringLiteral("The colours that come with the pattern."), Qt::ToolTipRole);
    ui->colorFromCombo->setItemData(
        1,
        QStringLiteral("The colours you choose under Colours."),
        Qt::ToolTipRole);

    for(int i = 0; i < SpatialPatternKernelCount(); i++)
    {
        ui->kernelCombo->addItem(SpatialPatternKernelDisplayName(i));
    }

    for(int i = 0; i < StripPatternSurface::COUNT; i++)
    {
        ui->unfoldCombo->addItem(UnfoldLabel(i));
    }
}

bool StripKernelColormapPanel::useStripColormap() const
{
    return ui->sourceCombo->currentIndex() == 1;
}

int StripKernelColormapPanel::kernelId() const
{
    return std::clamp(ui->kernelCombo->currentIndex(), 0, SpatialPatternKernelCount() - 1);
}

float StripKernelColormapPanel::kernelRepeats() const
{
    return (float)std::max(1, repeats_row_->slider()->value());
}

int StripKernelColormapPanel::unfoldMode() const
{
    return std::clamp(ui->unfoldCombo->currentIndex(), 0, StripPatternSurface::COUNT - 1);
}

float StripKernelColormapPanel::directionDeg() const
{
    return (float)dir_row_->slider()->value();
}

int StripKernelColormapPanel::colorFrom() const
{
    return std::clamp(ui->colorFromCombo->currentIndex(), 0, 1);
}

void StripKernelColormapPanel::mirrorStateFromEffect(bool on, int kernel, float rep, int unfold, float dir_deg, int color_from)
{
    {
        QSignalBlocker b(ui->sourceCombo);
        ui->sourceCombo->setCurrentIndex(on ? 1 : 0);
    }
    {
        QSignalBlocker b(ui->kernelCombo);
        ui->kernelCombo->setCurrentIndex(std::clamp(kernel, 0, SpatialPatternKernelCount() - 1));
    }
    {
        QSignalBlocker b(ui->colorFromCombo);
        ui->colorFromCombo->setCurrentIndex(std::clamp(color_from, 0, 1));
    }
    {
        QSignalBlocker b(ui->unfoldCombo);
        ui->unfoldCombo->setCurrentIndex(
            std::clamp(unfold, 0, StripPatternSurface::COUNT - 1));
    }
    SyncEffectSliderValue(repeats_row_->slider(), (int)std::clamp(rep, 1.0f, 40.0f));
    const int d = (int)std::fmod(dir_deg + 360.0f, 360.0f);
    SyncEffectSliderValue(dir_row_->slider(), d);
    refreshSecondaryEnabled();
}

void StripKernelColormapPanel::refreshSecondaryEnabled()
{
    const bool on = useStripColormap();
    const int unfold_idx = ui->unfoldCombo->currentIndex();
    const bool disable_angle =
        unfold_idx == StripPatternSurface::EffectPhaseOnly ||
        unfold_idx == StripPatternSurface::AlongX ||
        unfold_idx == StripPatternSurface::AlongY ||
        unfold_idx == StripPatternSurface::AlongZ ||
        unfold_idx == StripPatternSurface::DiagonalXYZ ||
        unfold_idx == StripPatternSurface::Manhattan01;

    ui->kernelCaption->setVisible(on);
    ui->kernelCombo->setVisible(on);
    ui->colorFromCaption->setVisible(on);
    ui->colorFromCombo->setVisible(on);
    ui->repeatsCaption->setVisible(on);
    repeats_row_->setVisible(on);
    ui->unfoldCaption->setVisible(on);
    ui->unfoldCombo->setVisible(on);
    ui->dirCaption->setVisible(on && !disable_angle);
    dir_row_->setVisible(on && !disable_angle);
    ui->hintLabel->setText(!on ? tr("The effect in the colours you choose here.")
                           : colorFrom() == ColorFromEffect
                               ? tr("The effect keeps its shape. The pattern moves through it, in the colours below.")
                               : tr("The effect keeps its shape. The pattern moves through it, in its own colours."));
}

void StripKernelColormapPanel::onLayoutChanged()
{
    refreshSecondaryEnabled();
    emit colormapChanged();
}
