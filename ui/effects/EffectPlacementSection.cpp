// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectPlacementSection.h"
#include "EffectSliderPromote.h"
#include "PluginUiUtils.h"
#include "PluginSegmented.h"
#include "PluginTheme.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <iterator>

static QDoubleSpinBox* MakeSpin(QWidget* parent, double min, double max, const QString& suffix, const QString& tip)
{
    QDoubleSpinBox* spin = new QDoubleSpinBox(parent);
    spin->setRange(min, max);
    spin->setDecimals(0);
    spin->setSuffix(suffix);
    spin->setKeyboardTracking(false);
    spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    spin->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    PluginTheme::MakePlainValueBox(spin);
    spin->setToolTip(tip);
    spin->setAccessibleName(tip);
    spin->setFixedWidth(64);
    /* The wheel only changes a value you clicked into, so scrolling the card never moves the box. */
    spin->setFocusPolicy(Qt::StrongFocus);
    return spin;
}

static QSlider* MakeSlider(QWidget* parent, int min, int max, const QString& tip)
{
    QSlider* slider = new QSlider(Qt::Horizontal, parent);
    slider->setRange(min, max);
    slider->setToolTip(tip);
    slider->setFocusPolicy(Qt::StrongFocus);
    slider->setMinimumWidth(0);
    return slider;
}

/* Quick spots. Left to right, up and front to back: where the middle is and how long, as a part of the room. */
static constexpr double kSpots[][6] = {{0.25, 0.5, 0.5, 0.5, 1.0, 1.0}, {0.75, 0.5, 0.5, 0.5, 1.0, 1.0},
                                       {0.5, 0.5, 0.25, 1.0, 1.0, 0.5}, {0.5, 0.5, 0.75, 1.0, 1.0, 0.5},
                                       {0.5, 0.25, 0.5, 1.0, 0.5, 1.0}, {0.5, 0.75, 0.5, 1.0, 0.5, 1.0},
                                       {0.5, 0.5, 0.5, 0.5, 0.5, 0.5}};

EffectPlacementSection::EffectPlacementSection(QWidget* parent)
    : PluginCardSection(tr("Placement"), parent)
{
    setHeaderToolTip(tr("Where this layer lights: all its lights, or a box you can drag in the 3D view."));

    volume_rows_ = new QWidget(this);
    QVBoxLayout* rows = new QVBoxLayout(volume_rows_);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(8);

    /* All lights | Only in a box */
    whole_room_ = new PluginSegmentButton(tr("All lights"), volume_rows_);
    whole_room_->setToolTip(tr("The layer lights every LED it is for."));
    in_box_ = new PluginSegmentButton(tr("Only in a box"), volume_rows_);
    in_box_->setToolTip(tr("The layer only lights inside a box. Drag the box in the 3D view or use the sliders."));
    rows->addLayout(PluginMakeSegmented({whole_room_, in_box_}, this));
    connect(whole_room_, &QAbstractButton::clicked, this, [this]() {
        if(!fills_room_)
        {
            emit fillRoomRequested();
        }
    });
    connect(in_box_, &QAbstractButton::clicked, this, [this]() {
        if(fills_room_)
        {
            emit placeBoxRequested();
        }
    });

    room_hint_ = new QLabel(tr("Lights every light it is for. Choose \"Only in a box\" to light just a part of the room."),
                            volume_rows_);
    room_hint_->setWordWrap(true);
    room_hint_->setForegroundRole(QPalette::PlaceholderText);
    rows->addWidget(room_hint_);

    /* The box: Move | Size | Turn, then that tool's three sliders. */
    box_rows_ = new QWidget(volume_rows_);
    QVBoxLayout* box_layout = new QVBoxLayout(box_rows_);
    box_layout->setContentsMargins(0, 0, 0, 0);
    box_layout->setSpacing(6);
    QLabel* box_hint = new QLabel(tr("Only the lights inside the box light up. Start with a quick spot, then drag the box in the "
                                     "3D view or use the sliders."),
                                  box_rows_);
    box_hint->setWordWrap(true);
    box_hint->setForegroundRole(QPalette::PlaceholderText);
    box_layout->addWidget(box_hint);
    quick_spot_ = new QComboBox(box_rows_);
    quick_spot_->setAccessibleName(tr("Quick spot"));
    quick_spot_->setToolTip(tr("Puts the box in one part of the room"));
    quick_spot_->addItems({tr("My own place"), tr("Left half"), tr("Right half"), tr("Front half"), tr("Back half"), tr("Lower half"),
                           tr("Upper half"), tr("Middle of the room")});
    PluginUiGuardWheel(quick_spot_);
    connect(quick_spot_, &QComboBox::activated, this, &EffectPlacementSection::putInQuickSpot);
    QHBoxLayout* quick_row = new QHBoxLayout();
    quick_row->setContentsMargins(0, 0, 0, 0);
    QLabel* const quick_caption = new QLabel(tr("Quick spot"), box_rows_);
    quick_caption->setMinimumWidth(kCaptionWidth);
    quick_row->setSpacing(kCaptionGap);
    quick_row->addWidget(quick_caption);
    quick_row->addWidget(quick_spot_, 1);
    box_layout->addLayout(quick_row);

    tool_buttons_[Move] = new PluginSegmentButton(tr("Move"), box_rows_);
    tool_buttons_[Size] = new PluginSegmentButton(tr("Size"), box_rows_);
    tool_buttons_[Turn] = new PluginSegmentButton(tr("Turn"), box_rows_);
    tool_buttons_[Move]->setToolTip(tr("Move the box (W in the 3D view)"));
    tool_buttons_[Size]->setToolTip(tr("Resize the box (R in the 3D view)"));
    tool_buttons_[Turn]->setToolTip(tr("Turn the box (E in the 3D view)"));
    box_layout->addLayout(PluginMakeSegmented({tool_buttons_[Move], tool_buttons_[Size], tool_buttons_[Turn]}, this));
    for(int t = 0; t < 3; t++)
    {
        connect(tool_buttons_[t], &QAbstractButton::clicked, this, [this, t]() {
            setTool((Tool)t);
            emit toolChanged(t);
        });
    }

    const QString names[3][3] = {{tr("Left-right"), tr("Height"), tr("Front-back")},
                                 {tr("Width"), tr("Height"), tr("Depth")},
                                 {tr("Tilt"), tr("Turn"), tr("Roll")}};
    const QString tips[3][3] = {
        {tr("How far the box's centre is from the left wall"),
         tr("How high the box's centre is above the floor"),
         tr("How far the box's centre is from the front wall")},
        {tr("Box width (left-right)"), tr("Box height"), tr("Box depth (front-back)")},
        {tr("Tilt forward or back"), tr("Turn left or right"), tr("Roll sideways")}};
    const QString cm = tr(" cm");
    const QString deg = QStringLiteral("°");
    for(int page = 0; page < 3; page++)
    {
        pages_[page] = new QWidget(box_rows_);
        QGridLayout* grid = new QGridLayout(pages_[page]);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(kCaptionGap);
        grid->setVerticalSpacing(6);
        for(int i = 0; i < 3; i++)
        {
            QDoubleSpinBox* spin = nullptr;
            QSlider* slider = nullptr;
            if(page == Move)
            {
                spin = pos_[i] = MakeSpin(pages_[page], -100000, 100000, cm, tips[page][i]);
                slider = pos_slider_[i] = MakeSlider(pages_[page], 0, 500, tips[page][i]);
            }
            else if(page == Size)
            {
                spin = size_[i] = MakeSpin(pages_[page], 1, 100000, cm, tips[page][i]);
                slider = size_slider_[i] = MakeSlider(pages_[page], 1, 500, tips[page][i]);
            }
            else
            {
                spin = rot_[i] = MakeSpin(pages_[page], -180, 180, deg, tips[page][i]);
                spin->setWrapping(true);
                slider = rot_slider_[i] = MakeSlider(pages_[page], -180, 180, tips[page][i]);
            }
            QLabel* caption = new QLabel(names[page][i], pages_[page]);
            caption->setMinimumWidth(kCaptionWidth);
            grid->addWidget(caption, i, 0);
            grid->addWidget(slider, i, 1);
            grid->addWidget(spin, i, 2);
            PluginUiGuardWheel(spin);
            PluginUiGuardWheel(slider);
            connect(slider, &QSlider::valueChanged, this, [spin](int v) {
                if(std::lround(spin->value()) != v)
                {
                    spin->setValue(v);
                }
            });
            connect(spin, &QDoubleSpinBox::valueChanged, this, [this, slider](double v) {
                {
                    QSignalBlocker block(slider);
                    slider->setValue((int)std::lround(v));
                }
                fills_room_ = false;
                updateSummary();
                emit boxEdited();
            });
        }
        grid->setColumnStretch(1, 1);
        box_layout->addWidget(pages_[page]);
    }

    QHBoxLayout* buttons = new QHBoxLayout();
    buttons->setContentsMargins(0, 0, 0, 0);
    fit_zone_ = new QPushButton(tr("Fit round my lights"), box_rows_);
    fit_zone_->setToolTip(tr("Puts the box tightly round the lights this layer is for"));
    buttons->addWidget(fit_zone_);
    buttons->addStretch(1);
    box_layout->addLayout(buttons);
    connect(fit_zone_, &QPushButton::clicked, this, &EffectPlacementSection::fitToZoneRequested);
    rows->addWidget(box_rows_);

    body()->addWidget(volume_rows_);
    setTool(Move);
    updateSummary();
}

void EffectPlacementSection::setTool(Tool tool)
{
    tool_ = tool;
    for(int t = 0; t < 3; t++)
    {
        QSignalBlocker block(tool_buttons_[t]);
        tool_buttons_[t]->setChecked(t == tool);
        pages_[t]->setVisible(t == tool);
    }
}

void EffectPlacementSection::setRoomSize(double width_cm, double height_cm, double depth_cm)
{
    const double room[3] = {width_cm, height_cm, depth_cm};
    std::copy(room, room + 3, room_cm_);
    for(int i = 0; i < 3; i++)
    {
        const int top = std::max(10, (int)std::lround(room[i]));
        for(QSlider* slider : {pos_slider_[i], size_slider_[i]})
        {
            if(slider->maximum() != top)
            {
                QSignalBlocker block(slider);
                slider->setMaximum(top);
            }
        }
    }
}

/** `spot`: its place in the list. */
EffectPlacementSection::Box EffectPlacementSection::quickSpotBox(int spot) const
{
    const double* const at = kSpots[spot - 1];
    Box b;
    b.x_cm = at[0] * room_cm_[0];
    b.y_cm = at[1] * room_cm_[1];
    b.z_cm = at[2] * room_cm_[2];
    b.w_cm = at[3] * room_cm_[0];
    b.h_cm = at[4] * room_cm_[1];
    b.d_cm = at[5] * room_cm_[2];
    return b;
}

void EffectPlacementSection::putInQuickSpot(int spot)
{
    if(spot < 1 || spot > (int)std::size(kSpots))
    {
        showQuickSpot();
        return;
    }
    setBox(quickSpotBox(spot), false);
    emit boxEdited();
}

/* The list says which spot the box is in now, or that it is none of them. */
void EffectPlacementSection::showQuickSpot()
{
    const Box now = box();
    int spot = (int)std::size(kSpots);
    for(; spot > 0; --spot)
    {
        const Box b = quickSpotBox(spot);
        const double off[] = {now.x_cm - b.x_cm, now.y_cm - b.y_cm, now.z_cm - b.z_cm, now.w_cm - b.w_cm, now.h_cm - b.h_cm,
                              now.d_cm - b.d_cm, now.pitch,         now.yaw,           now.roll};
        if(std::all_of(std::begin(off), std::end(off), [](double d) { return std::abs(d) < 1.0; }))
        {
            break;
        }
    }
    const QSignalBlocker block(quick_spot_);
    quick_spot_->setCurrentIndex(spot);
}

void EffectPlacementSection::setBox(const Box& b, bool fills_room)
{
    const double p[3] = {b.x_cm, b.y_cm, b.z_cm};
    const double s[3] = {b.w_cm, b.h_cm, b.d_cm};
    const double r[3] = {b.pitch, b.yaw, b.roll}; /* tilt, turn, roll */
    for(int i = 0; i < 3; i++)
    {
        const std::pair<QDoubleSpinBox*, QSlider*> fields[3] = {
            {pos_[i], pos_slider_[i]}, {size_[i], size_slider_[i]}, {rot_[i], rot_slider_[i]}};
        const double values[3] = {p[i], s[i], r[i]};
        for(int f = 0; f < 3; f++)
        {
            /* Leave a field alone while it is being typed into or dragged. */
            if(fields[f].first->hasFocus() || fields[f].second->isSliderDown())
            {
                continue;
            }
            QSignalBlocker bs(fields[f].first), bl(fields[f].second);
            fields[f].first->setValue(values[f]);
            fields[f].second->setValue((int)std::lround(values[f]));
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
    showQuickSpot();
    setChanged(volume_visible_ && !fills_room_);
    if(!volume_visible_)
    {
        setSummary(QString());
    }
    else if(fills_room_)
    {
        setSummary(tr("All lights"));
    }
    else
    {
        setSummary(tr("Box · %1 × %2 × %3 cm").arg(size_[0]->value()).arg(size_[1]->value()).arg(size_[2]->value()));
    }
}
