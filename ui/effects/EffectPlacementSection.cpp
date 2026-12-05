// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectPlacementSection.h"

#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace
{
QDoubleSpinBox* MakeSpin(QWidget* parent, double min, double max, const QString& suffix, const QString& tip)
{
    QDoubleSpinBox* spin = new QDoubleSpinBox(parent);
    spin->setRange(min, max);
    spin->setDecimals(0);
    spin->setSuffix(suffix);
    spin->setKeyboardTracking(false);
    spin->setAccelerated(true);
    spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    spin->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    spin->setToolTip(tip);
    spin->setAccessibleName(tip);
    spin->setMinimumWidth(0);
    spin->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    return spin;
}
}

EffectPlacementSection::EffectPlacementSection(QWidget* parent)
    : PluginCardSection(tr("Placement"), parent)
{
    setHeaderToolTip(tr("Where this layer sits in the room. Drag the box in the 3D view or type exact values."));

    volume_rows_ = new QWidget(this);
    QVBoxLayout* rows = new QVBoxLayout(volume_rows_);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(4);

    QGridLayout* grid = new QGridLayout();
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(4);
    grid->setVerticalSpacing(4);
    const QString axis[3] = {QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
    const QString size_axis[3] = {tr("width"), tr("height"), tr("depth")};
    const QString rot_axis[3] = {tr("around X (pitch)"), tr("around Y (yaw)"), tr("around Z (roll)")};
    const QString cm = tr(" cm");
    const QString deg = QStringLiteral("\u00B0");
    /* Column headings: X / Y / Z for position and size, yaw / pitch / roll for rotation
       (in each field's tooltip). Y is up. */
    for(int i = 0; i < 3; i++)
    {
        QLabel* head = new QLabel(axis[i], volume_rows_);
        head->setAlignment(Qt::AlignCenter);
        head->setForegroundRole(QPalette::PlaceholderText);
        grid->addWidget(head, 0, i + 1);
    }
    grid->addWidget(new QLabel(tr("Position"), volume_rows_), 1, 0);
    grid->addWidget(new QLabel(tr("Size"), volume_rows_), 2, 0);
    grid->addWidget(new QLabel(tr("Rotation"), volume_rows_), 3, 0);
    for(int i = 0; i < 3; i++)
    {
        pos_[i] = MakeSpin(volume_rows_, -100000, 100000, cm,
                           tr("Centre %1, from the room's corner (Y is height above the floor)").arg(axis[i]));
        size_[i] = MakeSpin(volume_rows_, 1, 100000, cm, tr("Box %1").arg(size_axis[i]));
        rot_[i] = MakeSpin(volume_rows_, -180, 180, deg, tr("Rotation: %1").arg(rot_axis[i]));
        rot_[i]->setWrapping(true);
        pos_[i]->setToolTip(pos_[i]->toolTip() + tr(". Scroll or type."));
        grid->addWidget(pos_[i], 1, i + 1);
        grid->addWidget(size_[i], 2, i + 1);
        grid->addWidget(rot_[i], 3, i + 1);
        for(QDoubleSpinBox* spin : {pos_[i], size_[i], rot_[i]})
        {
            connect(spin, &QDoubleSpinBox::valueChanged, this, [this]() {
                fills_room_ = false;
                updateSummary();
                emit boxEdited();
            });
        }
    }
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(2, 1);
    grid->setColumnStretch(3, 1);
    rows->addLayout(grid);

    QHBoxLayout* buttons = new QHBoxLayout();
    buttons->setContentsMargins(0, 0, 0, 0);
    fill_room_ = new QPushButton(tr("Fill room"), volume_rows_);
    fill_room_->setToolTip(tr("Cover the whole room (no box)"));
    fit_zone_ = new QPushButton(tr("Fit to zone"), volume_rows_);
    fit_zone_->setToolTip(tr("Size the box to the LEDs in this layer's zone"));
    buttons->addWidget(fill_room_);
    buttons->addWidget(fit_zone_);
    buttons->addStretch(1);
    rows->addLayout(buttons);
    connect(fill_room_, &QPushButton::clicked, this, &EffectPlacementSection::fillRoomRequested);
    connect(fit_zone_, &QPushButton::clicked, this, &EffectPlacementSection::fitToZoneRequested);

    body()->addWidget(volume_rows_);
    updateSummary();
}

void EffectPlacementSection::setBox(const Box& b, bool fills_room)
{
    const double p[3] = {b.x_cm, b.y_cm, b.z_cm};
    const double s[3] = {b.w_cm, b.h_cm, b.d_cm};
    const double r[3] = {b.pitch, b.yaw, b.roll}; /* columns are X, Y, Z */
    for(int i = 0; i < 3; i++)
    {
        QSignalBlocker bp(pos_[i]), bs(size_[i]), br(rot_[i]);
        pos_[i]->setValue(p[i]);
        size_[i]->setValue(s[i]);
        rot_[i]->setValue(r[i]);
    }
    fills_room_ = fills_room;
    updateSummary();
}

EffectPlacementSection::Box EffectPlacementSection::box() const
{
    Box b;
    b.x_cm = pos_[0]->value();
    b.y_cm = pos_[1]->value();
    b.z_cm = pos_[2]->value();
    b.w_cm = size_[0]->value();
    b.h_cm = size_[1]->value();
    b.d_cm = size_[2]->value();
    b.pitch = rot_[0]->value();
    b.yaw = rot_[1]->value();
    b.roll = rot_[2]->value();
    return b;
}

void EffectPlacementSection::setVolumeControlsVisible(bool visible)
{
    volume_visible_ = visible;
    volume_rows_->setVisible(visible);
    updateSummary();
}

void EffectPlacementSection::updateSummary()
{
    fill_room_->setEnabled(!fills_room_);
    setChanged(volume_visible_ && !fills_room_);
    if(!volume_visible_)
    {
        setSummary(QString());
    }
    else if(fills_room_)
    {
        setSummary(tr("Fills the room"));
    }
    else
    {
        setSummary(tr("%1 × %2 × %3 cm").arg(size_[0]->value()).arg(size_[1]->value()).arg(size_[2]->value()));
    }
}
