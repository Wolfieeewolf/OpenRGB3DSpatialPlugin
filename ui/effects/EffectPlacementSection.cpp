// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectPlacementSection.h"

#include <QButtonGroup>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>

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
    /* The wheel only changes a value you clicked into, so scrolling the card never moves the box. */
    spin->setFocusPolicy(Qt::StrongFocus);
    return spin;
}

QLabel* SmallMuted(const QString& text, QWidget* parent)
{
    QLabel* label = new QLabel(text, parent);
    label->setAlignment(Qt::AlignCenter);
    label->setForegroundRole(QPalette::PlaceholderText);
    QFont f = label->font();
    f.setPointSizeF(std::max(7.0, f.pointSizeF() - 1.0));
    label->setFont(f);
    return label;
}
}

EffectPlacementSection::EffectPlacementSection(QWidget* parent)
    : PluginCardSection(tr("Placement"), parent)
{
    setHeaderToolTip(tr("Where this layer lights: the whole room, or a box you can drag in the 3D view."));

    volume_rows_ = new QWidget(this);
    QVBoxLayout* rows = new QVBoxLayout(volume_rows_);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(8);

    /* Whole room | Box in the room */
    QHBoxLayout* choice = new QHBoxLayout();
    choice->setContentsMargins(0, 0, 0, 0);
    choice->setSpacing(4);
    whole_room_ = new QPushButton(tr("Whole room"), volume_rows_);
    whole_room_->setToolTip(tr("The layer lights every LED in the room (or its zone)."));
    in_box_ = new QPushButton(tr("Box in the room"), volume_rows_);
    in_box_->setToolTip(tr("The layer only lights inside a box. Drag the box in the 3D view or type values below."));
    QButtonGroup* group = new QButtonGroup(this);
    for(QPushButton* b : {whole_room_, in_box_})
    {
        b->setCheckable(true);
        group->addButton(b);
        choice->addWidget(b, 1);
    }
    rows->addLayout(choice);
    connect(whole_room_, &QPushButton::clicked, this, [this]() {
        if(!fills_room_)
        {
            emit fillRoomRequested();
        }
    });
    connect(in_box_, &QPushButton::clicked, this, [this]() {
        if(fills_room_)
        {
            emit placeBoxRequested();
        }
    });

    room_hint_ = new QLabel(tr("Lights the whole room. Choose \"Box in the room\" to light only part of it."),
                            volume_rows_);
    room_hint_->setWordWrap(true);
    room_hint_->setForegroundRole(QPalette::PlaceholderText);
    rows->addWidget(room_hint_);

    /* The box: three rows of three, each field named above it in plain words. */
    box_rows_ = new QWidget(volume_rows_);
    QGridLayout* grid = new QGridLayout(box_rows_);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(2);
    const QString pos_names[3] = {tr("Left-right"), tr("Height"), tr("Front-back")};
    const QString size_names[3] = {tr("Width"), tr("Height"), tr("Depth")};
    const QString rot_names[3] = {tr("Tilt"), tr("Turn"), tr("Roll")};
    const QString pos_tips[3] = {tr("How far the box's centre is from the left wall"),
                                 tr("How high the box's centre is above the floor"),
                                 tr("How far the box's centre is from the front wall")};
    const QString rot_tips[3] = {tr("Tilt forward or back (around left-right)"),
                                 tr("Turn left or right (around the vertical)"),
                                 tr("Roll sideways (around front-back)")};
    const QString cm = tr(" cm");
    const QString deg = QStringLiteral("°");
    const QString titles[3] = {tr("Centre"), tr("Size"), tr("Rotation")};
    for(int block = 0; block < 3; block++)
    {
        const int head_row = block * 2;
        const int field_row = head_row + 1;
        const QString* names = block == 0 ? pos_names : (block == 1 ? size_names : rot_names);
        for(int i = 0; i < 3; i++)
        {
            QLabel* head = SmallMuted(names[i], box_rows_);
            head->setContentsMargins(0, block > 0 ? 6 : 0, 0, 0);   /* gap between the three rows */
            grid->addWidget(head, head_row, i + 1);
        }
        QLabel* title = new QLabel(titles[block], box_rows_);
        grid->addWidget(title, field_row, 0);
    }
    for(int i = 0; i < 3; i++)
    {
        pos_[i] = MakeSpin(box_rows_, -100000, 100000, cm, pos_tips[i]);
        size_[i] = MakeSpin(box_rows_, 1, 100000, cm, tr("Box %1").arg(size_names[i].toLower()));
        rot_[i] = MakeSpin(box_rows_, -180, 180, deg, rot_tips[i]);
        rot_[i]->setWrapping(true);
        grid->addWidget(pos_[i], 1, i + 1);
        grid->addWidget(size_[i], 3, i + 1);
        grid->addWidget(rot_[i], 5, i + 1);
        for(QDoubleSpinBox* spin : {pos_[i], size_[i], rot_[i]})
        {
            spin->installEventFilter(this);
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
    rows->addWidget(box_rows_);

    QHBoxLayout* buttons = new QHBoxLayout();
    buttons->setContentsMargins(0, 0, 0, 0);
    fit_zone_ = new QPushButton(tr("Fit to zone"), box_rows_);
    fit_zone_->setToolTip(tr("Size the box to the LEDs in this layer's zone"));
    buttons->addWidget(fit_zone_);
    buttons->addStretch(1);
    grid->addLayout(buttons, 6, 0, 1, 4);
    connect(fit_zone_, &QPushButton::clicked, this, &EffectPlacementSection::fitToZoneRequested);

    body()->addWidget(volume_rows_);
    updateSummary();
}

bool EffectPlacementSection::eventFilter(QObject* watched, QEvent* event)
{
    if(event->type() == QEvent::Wheel)
    {
        QWidget* w = qobject_cast<QWidget*>(watched);
        if(w && !w->hasFocus())
        {
            event->ignore();
            return true;   /* let the card scroll instead */
        }
    }
    return PluginCardSection::eventFilter(watched, event);
}

void EffectPlacementSection::setBox(const Box& b, bool fills_room)
{
    const double p[3] = {b.x_cm, b.y_cm, b.z_cm};
    const double s[3] = {b.w_cm, b.h_cm, b.d_cm};
    const double r[3] = {b.pitch, b.yaw, b.roll}; /* tilt, turn, roll */
    for(int i = 0; i < 3; i++)
    {
        /* Leave a field alone while it is being typed into. */
        for(QDoubleSpinBox* spin : {pos_[i], size_[i], rot_[i]})
        {
            if(spin->hasFocus())
            {
                continue;
            }
            QSignalBlocker block(spin);
            const double v = spin == pos_[i] ? p[i] : (spin == size_[i] ? s[i] : r[i]);
            spin->setValue(v);
        }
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
    {
        QSignalBlocker a(whole_room_), b(in_box_);
        whole_room_->setChecked(fills_room_);
        in_box_->setChecked(!fills_room_);
    }
    room_hint_->setVisible(fills_room_);
    box_rows_->setVisible(!fills_room_);
    setChanged(volume_visible_ && !fills_room_);
    if(!volume_visible_)
    {
        setSummary(QString());
    }
    else if(fills_room_)
    {
        setSummary(tr("Whole room"));
    }
    else
    {
        setSummary(tr("%1 × %2 × %3 cm").arg(size_[0]->value()).arg(size_[1]->value()).arg(size_[2]->value()));
    }
}
