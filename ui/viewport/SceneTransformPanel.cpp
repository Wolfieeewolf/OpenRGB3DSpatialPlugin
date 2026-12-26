// SPDX-License-Identifier: GPL-2.0-or-later

#include "SceneTransformPanel.h"
#include "OpenRGB3DSpatialTab.h"
#include "GridSpaceUtils.h"
#include "PluginUiUtils.h"
#include "EffectSliderPromote.h"
#include "PositionAxisDragController.h"
#include "ui_SceneTransformPanel.h"

#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QSlider>
#include <cmath>

static void ConfigureTransformAxisGrid(QGridLayout* layout)
{
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setHorizontalSpacing(10);
    layout->setVerticalSpacing(6);
    layout->setColumnStretch(0, 0);
    layout->setColumnStretch(1, 1);
}

/** Shows a spin box and its slider as one slider row; what they do is wired in bindTab. */
static void PromoteTransformAxisRow(QGridLayout* grid,
                             int row,
                             QLabel* caption,
                             QSlider* slider,
                             QDoubleSpinBox* spin,
                             int spin_min_width)
{
    grid->removeWidget(caption);
    grid->removeWidget(slider);
    grid->removeWidget(spin);

    spin->setMinimumWidth(spin_min_width);
    EffectDoubleSliderRow* axis_row = new EffectDoubleSliderRow(grid->parentWidget());
    axis_row->adoptExistingSpinAndSlider(spin, slider);

    grid->addWidget(caption, row, 0);
    grid->addWidget(axis_row, row, 1);
}

static void WireRotationRow(OpenRGB3DSpatialTab* tab, QSlider* slider, QDoubleSpinBox* spin, int axis)
{
    slider->setRange(-180, 180);
    slider->setToolTip(QStringLiteral("Rotation in degrees."));
    spin->setRange(-180, 180);
    spin->setDecimals(1);
    spin->setSuffix(QString::fromUtf8(" °"));
    spin->setToolTip(QStringLiteral("Rotation in degrees."));

    QObject::connect(slider, &QSlider::valueChanged, spin, &QDoubleSpinBox::setValue);
    QObject::connect(spin, &QDoubleSpinBox::valueChanged, tab, [tab, slider, axis](double value) {
        {
            const QSignalBlocker block(slider);
            slider->setValue((int)std::lround(value));
        }
        tab->ApplyRotationComponent(axis, value);
    });
}

static void ShowAngle(QSlider* slider, QDoubleSpinBox* spin, float degrees)
{
    const QSignalBlocker block_slider(slider);
    const QSignalBlocker block_spin(spin);
    slider->setValue((int)std::lround(degrees));
    spin->setValue(degrees);
}

SceneTransformPanel::SceneTransformPanel(QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::SceneTransformPanel)
{
    ui->setupUi(this);

    PluginUiApplyMutedSecondaryLabel(ui->transformHelpLabel->label());

    ui->positionGroup->setToolTip(
        "Where the selected controller, reference point, or display plane sits in the room. Not the camera.");
    ui->rotationGroup->setToolTip(
        "Orientation of the selected controller, reference point, or display plane in the room. Not the camera view.");

    constexpr int kPosSpinMinWidth = 110;
    constexpr int kRotSpinMinWidth = 90;

    ConfigureTransformAxisGrid(ui->positionLayout);
    ConfigureTransformAxisGrid(ui->rotationLayout);

    PromoteTransformAxisRow(ui->positionLayout, 0, ui->posXCaption, ui->posXSlider, ui->posXSpin, kPosSpinMinWidth);
    PromoteTransformAxisRow(ui->positionLayout, 1, ui->posYCaption, ui->posYSlider, ui->posYSpin, kPosSpinMinWidth);
    PromoteTransformAxisRow(ui->positionLayout, 2, ui->posZCaption, ui->posZSlider, ui->posZSpin, kPosSpinMinWidth);
    PromoteTransformAxisRow(ui->rotationLayout, 0, ui->rotXCaption, ui->rotXSlider, ui->rotXSpin, kRotSpinMinWidth);
    PromoteTransformAxisRow(ui->rotationLayout, 1, ui->rotYCaption, ui->rotYSlider, ui->rotYSpin, kRotSpinMinWidth);
    PromoteTransformAxisRow(ui->rotationLayout, 2, ui->rotZCaption, ui->rotZSlider, ui->rotZSpin, kRotSpinMinWidth);
    AlignGridCaptionColumn(ui->positionLayout, 0, 100);
    AlignGridCaptionColumn(ui->rotationLayout, 0, 100);
}

SceneTransformPanel::~SceneTransformPanel()
{
    delete ui;
}

void SceneTransformPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    const QString x_tip =
        QStringLiteral("Left\u2013right in mm. Drag the slider handle to move smoothly across the room width; "
                       "Shift = finer, Ctrl = medium. Wheel on slider: 0.1 mm per step.");
    const QString y_tip =
        QStringLiteral("Floor\u2013ceiling in mm. Drag handle across room height; Shift/Ctrl adjust sensitivity. Clamps to \u22650.");
    const QString z_tip =
        QStringLiteral("Front\u2013back in mm. Drag handle across room depth; Shift/Ctrl adjust sensitivity.");

    ui->posXSlider->setToolTip(x_tip);
    ui->posYSlider->setToolTip(y_tip);
    ui->posZSlider->setToolTip(z_tip);

    ui->posXSpin->setRange(-50000.0, 50000.0);
    ui->posYSpin->setRange(-50000.0, 50000.0);
    ui->posZSpin->setRange(-50000.0, 50000.0);
    ui->posXSpin->setToolTip(x_tip);
    ui->posYSpin->setToolTip(y_tip);
    ui->posZSpin->setToolTip(z_tip);

    pos_x_drag_ = std::make_unique<PositionAxisDragController>(tab, ui->posXSlider, ui->posXSpin, 0);
    pos_y_drag_ = std::make_unique<PositionAxisDragController>(tab, ui->posYSlider, ui->posYSpin, 1);
    pos_z_drag_ = std::make_unique<PositionAxisDragController>(tab, ui->posZSlider, ui->posZSpin, 2);

    WireRotationRow(tab, ui->rotXSlider, ui->rotXSpin, 0);
    WireRotationRow(tab, ui->rotYSlider, ui->rotYSpin, 1);
    WireRotationRow(tab, ui->rotZSlider, ui->rotZSpin, 2);
}

void SceneTransformPanel::showTransform(const Transform3D& transform)
{
    pos_x_drag_->setCurrentMm(GridUnitsToMM(transform.position.x, DEFAULT_GRID_SCALE_MM));
    pos_y_drag_->setCurrentMm(GridUnitsToMM(transform.position.y, DEFAULT_GRID_SCALE_MM));
    pos_z_drag_->setCurrentMm(GridUnitsToMM(transform.position.z, DEFAULT_GRID_SCALE_MM));
    ShowAngle(ui->rotXSlider, ui->rotXSpin, transform.rotation.x);
    ShowAngle(ui->rotYSlider, ui->rotYSpin, transform.rotation.y);
    ShowAngle(ui->rotZSlider, ui->rotZSpin, transform.rotation.z);
}

void SceneTransformPanel::setControlsEnabled(bool enabled)
{
    ui->positionGroup->setEnabled(enabled);
    ui->rotationGroup->setEnabled(enabled);
}
