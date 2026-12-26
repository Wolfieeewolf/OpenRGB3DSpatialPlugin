// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectGlobalSettingsPanel.h"
#include "OpenRGB3DSpatialTab.h"
#include "SpatialEffect3D.h"
#include "ui_EffectGlobalSettingsPanel.h"

#include <QComboBox>
#include <QLabel>
#include <QSizePolicy>
#include <algorithm>

EffectGlobalSettingsPanel::EffectGlobalSettingsPanel(QWidget* parent)
    : QGroupBox(parent)
    , ui(new Ui::EffectGlobalSettingsPanel)
{
    ui->setupUi(this);

    ui->settingsGrid->setColumnStretch(1, 1);

    alignSettingsLabelColumn();
}

EffectGlobalSettingsPanel::~EffectGlobalSettingsPanel()
{
    delete ui;
}

void EffectGlobalSettingsPanel::alignSettingsLabelColumn()
{
    QLabel* labels[] = {
        ui->zoneLabel,
        ui->originLabel,
        ui->boundsLabel,
        ui->volumeShapeLabel,
        ui->roomOutputSectionLabel,
    };

    int max_width = 0;
    for(QLabel* label : labels)
    {
        max_width = std::max(max_width, label->sizeHint().width());
    }

    for(QLabel* label : labels)
    {
        label->setMinimumWidth(max_width);
        label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    }
}

void EffectGlobalSettingsPanel::setRoomOutputSectionVisible(bool visible)
{
    ui->roomOutputSectionLabel->setVisible(visible);
    ui->roomOutputHost->setVisible(visible);
}

void EffectGlobalSettingsPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    if(!tab)
    {
        return;
    }

    ui->zoneCombo->setToolTip(
        tr("The lights this layer is for: all of them, one zone or one device."));
    ui->originCombo->setToolTip(
        tr("Spatial Anchor for this layer (fixed hubs, like Room box / world origin). "
           "Not used while the effect fills its space automatically. "
           "Default: your User reference point (where you sit), else Room box center. "
           "Room box center: geometric centre of the room. "
           "Mapped lights center: baked centre of controllers on the layout so desk clusters "
           "get a tight focus even in a large empty room; moving devices walks through the field. "
           "Rebaked when you start effects, load a layout, add/remove controllers, or pick this mode. "
           "Target zone center anchors to the zone box."));
    ui->boundsCombo->setToolTip(
        tr("The space this layer's effect fills. Automatic suits most setups, from one keyboard to a whole room."));

    tab->PopulateZoneTargetCombo(ui->zoneCombo, -1);
    connect(ui->zoneCombo, &QComboBox::currentIndexChanged, tab,
            &OpenRGB3DSpatialTab::effectZoneChanged);

    ui->originCombo->addItem(tr("Room box center"), QVariant(-1));
    ui->originCombo->addItem(tr("Mapped lights center"), QVariant(-4));
    ui->originCombo->addItem(tr("Target zone center"), QVariant(-2));
    ui->originCombo->addItem(tr("No anchor (world 0,0,0)"), QVariant(-3));
    connect(ui->originCombo, &QComboBox::currentIndexChanged, tab,
            &OpenRGB3DSpatialTab::effectOriginChanged);

    ui->boundsCombo->addItem(tr("Automatic"), QVariant((int)SpatialEffect3D::BOUNDS_MODE_LIGHTS));
    ui->boundsCombo->setItemData(
        0,
        tr("Fits the effect round the lights it is for and suits it to how many there are and how close together. "
           "It follows when you move, add or remove a device."),
        Qt::ToolTipRole);
    ui->boundsCombo->addItem(tr("Whole room"), QVariant((int)SpatialEffect3D::BOUNDS_MODE_GLOBAL));
    ui->boundsCombo->setItemData(1, tr("The effect fills the room, also where there are no lights."), Qt::ToolTipRole);
    ui->boundsCombo->addItem(tr("Tight round the zone"), QVariant((int)SpatialEffect3D::BOUNDS_MODE_TARGET_ZONE));
    ui->boundsCombo->setItemData(2, tr("The effect ends exactly at the outermost lights of the layer's zone."), Qt::ToolTipRole);
    connect(ui->boundsCombo, &QComboBox::currentIndexChanged, tab,
            &OpenRGB3DSpatialTab::effectBoundsChanged);

    ui->volumeShapeCombo->setToolTip(
        tr("Hard occupancy bound for this layer (tight fit, no exterior soft buffer). "
           "Resize and place with the viewport gizmo."));
    ui->volumeShapeCombo->addItem(tr("Box"), QVariant((int)SpatialEffect3D::VOLUME_SHAPE_BOX));
    ui->volumeShapeCombo->addItem(tr("Sphere"), QVariant((int)SpatialEffect3D::VOLUME_SHAPE_SPHERE));
    ui->volumeShapeCombo->addItem(tr("Cylinder"), QVariant((int)SpatialEffect3D::VOLUME_SHAPE_CYLINDER));
    ui->volumeShapeCombo->addItem(tr("Cone"), QVariant((int)SpatialEffect3D::VOLUME_SHAPE_CONE));
    ui->volumeShapeCombo->addItem(tr("Tetrahedron"), QVariant((int)SpatialEffect3D::VOLUME_SHAPE_TETRA));
    connect(ui->volumeShapeCombo, &QComboBox::currentIndexChanged, tab,
            &OpenRGB3DSpatialTab::effectVolumeShapeChanged);
}

QLabel* EffectGlobalSettingsPanel::zoneLabel() const { return ui->zoneLabel; }
QComboBox* EffectGlobalSettingsPanel::zoneCombo() const { return ui->zoneCombo; }
QLabel* EffectGlobalSettingsPanel::originLabelWidget() const { return ui->originLabel; }
QComboBox* EffectGlobalSettingsPanel::originCombo() const { return ui->originCombo; }
QLabel* EffectGlobalSettingsPanel::boundsLabel() const { return ui->boundsLabel; }
QComboBox* EffectGlobalSettingsPanel::boundsCombo() const { return ui->boundsCombo; }
QLabel* EffectGlobalSettingsPanel::volumeShapeLabel() const { return ui->volumeShapeLabel; }
QComboBox* EffectGlobalSettingsPanel::volumeShapeCombo() const { return ui->volumeShapeCombo; }
QWidget* EffectGlobalSettingsPanel::roomOutputHost() const { return ui->roomOutputHost; }
