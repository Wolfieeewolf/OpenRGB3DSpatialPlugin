// SPDX-License-Identifier: GPL-2.0-or-later

#include "PositionAxisDragController.h"
#include "OpenRGB3DSpatialTab.h"

#include <QDoubleSpinBox>
#include <QMouseEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

static constexpr int kSliderVisualRange = 1000;

PositionAxisDragController::PositionAxisDragController(OpenRGB3DSpatialTab* tab,
                                                       QSlider* slider,
                                                       QDoubleSpinBox* spin,
                                                       int axis)
    : tab_(tab)
    , slider_(slider)
    , spin_(spin)
    , axis_(axis)
{
    slider_->setRange(0, kSliderVisualRange);
    slider_->setSingleStep(1);
    slider_->setPageStep(10);
    slider_->installEventFilter(this);
    /* Arrow and page keys; the mouse goes through eventFilter. */
    connect(slider_, &QSlider::valueChanged, this, [this](int visual) {
        double min_mm = 0.0;
        double max_mm = 0.0;
        tab_->ScenePositionAxisLimitsMm(axis_, min_mm, max_mm);
        applyMm(min_mm + (max_mm - min_mm) * visual / kSliderVisualRange);
    });

    spin_->setDecimals(1);
    spin_->setSingleStep(0.1);
    spin_->setSuffix(QStringLiteral(" mm"));
    connect(spin_, &QDoubleSpinBox::valueChanged, this, &PositionAxisDragController::applyMm);
}

void PositionAxisDragController::applyMm(double mm)
{
    double min_mm = 0.0;
    double max_mm = 0.0;
    tab_->ScenePositionAxisLimitsMm(axis_, min_mm, max_mm);
    setCurrentMm(std::clamp(mm, min_mm, max_mm));
    tab_->ApplyScenePositionAbsoluteMm(axis_, current_mm_);
}

void PositionAxisDragController::setCurrentMm(double mm)
{
    current_mm_ = mm;
    {
        const QSignalBlocker block(spin_);
        spin_->setValue(mm);
    }

    double min_mm = 0.0;
    double max_mm = 0.0;
    tab_->ScenePositionAxisLimitsMm(axis_, min_mm, max_mm);
    const QSignalBlocker block(slider_);
    slider_->setValue(std::clamp((int)std::lround((mm - min_mm) / (max_mm - min_mm) * kSliderVisualRange), 0,
                                 kSliderVisualRange));
}

bool PositionAxisDragController::sliderHandleContains(const QPoint& pos) const
{
    QStyleOptionSlider opt;
    opt.initFrom(slider_);
    opt.subControls = QStyle::SC_All;
    opt.orientation = slider_->orientation();
    opt.minimum     = slider_->minimum();
    opt.maximum     = slider_->maximum();
    opt.sliderPosition = slider_->value();
    opt.sliderValue    = slider_->value();

    const QRect handle_rect =
        slider_->style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, slider_);
    return handle_rect.contains(pos);
}

double PositionAxisDragController::mmPerPixel() const
{
    double min_mm = 0.0;
    double max_mm = 0.0;
    tab_->ScenePositionAxisLimitsMm(axis_, min_mm, max_mm);
    return (max_mm - min_mm) / std::max(1, slider_->width());
}

void PositionAxisDragController::onDragDelta(int delta_px, Qt::KeyboardModifiers modifiers)
{
    if(delta_px == 0)
    {
        return;
    }

    double sensitivity = mmPerPixel();
    if(modifiers & Qt::ShiftModifier)
    {
        sensitivity *= 0.1;
    }
    if(modifiers & Qt::ControlModifier)
    {
        sensitivity *= 0.25;
    }

    applyMm(current_mm_ + (double)delta_px * sensitivity);
}

void PositionAxisDragController::onWheel(QWheelEvent* event)
{
    const QPoint angle = event->angleDelta();
    int steps          = 0;
    if(std::abs(angle.y()) >= std::abs(angle.x()))
    {
        steps = angle.y() > 0 ? 1 : (angle.y() < 0 ? -1 : 0);
    }
    else
    {
        steps = angle.x() > 0 ? 1 : (angle.x() < 0 ? -1 : 0);
    }
    if(steps == 0)
    {
        return;
    }

    double step_mm = 0.1;
    if(event->modifiers() & Qt::ShiftModifier)
    {
        step_mm = 1.0;
    }
    if(event->modifiers() & Qt::ControlModifier)
    {
        step_mm = 0.5;
    }

    applyMm(current_mm_ + (double)steps * step_mm);
    event->accept();
}

bool PositionAxisDragController::eventFilter(QObject* watched, QEvent* event)
{
    if(watched != slider_)
    {
        return QObject::eventFilter(watched, event);
    }

    switch(event->type())
    {
        case QEvent::MouseButtonPress:
        {
            QMouseEvent* mouse = static_cast<QMouseEvent*>(event);
            if(mouse->button() != Qt::LeftButton)
            {
                break;
            }
            if(!sliderHandleContains(mouse->pos()))
            {
                return true;
            }
            dragging_      = true;
            last_global_x_ = (int)mouse->globalPosition().x();
            return true;
        }
        case QEvent::MouseMove:
        {
            if(!dragging_)
            {
                break;
            }
            QMouseEvent* mouse = static_cast<QMouseEvent*>(event);
            const int   global_x = (int)mouse->globalPosition().x();
            const int   delta_px = global_x - last_global_x_;
            last_global_x_       = global_x;
            onDragDelta(delta_px, mouse->modifiers());
            return true;
        }
        case QEvent::MouseButtonRelease:
        {
            if(dragging_ && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton)
            {
                dragging_ = false;
                return true;
            }
            break;
        }
        case QEvent::Wheel:
            onWheel(static_cast<QWheelEvent*>(event));
            return true;
        default:
            break;
    }

    return QObject::eventFilter(watched, event);
}
