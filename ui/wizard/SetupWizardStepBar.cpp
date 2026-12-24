// SPDX-License-Identifier: GPL-2.0-or-later

#include "SetupWizardStepBar.h"
#include "PluginTheme.h"
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

static constexpr double kRadius = 14.0;
static constexpr double kTop = 6.0;       /* space above the circles */
static constexpr double kLabelGap = 6.0;  /* circle to its name */

SetupWizardStepBar::SetupWizardStepBar(const QStringList& names, QWidget* parent)
    : QWidget(parent), names_(names), hidden_((size_t)names.size(), false)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void SetupWizardStepBar::SetHidden(int step, bool hidden)
{
    if(step >= 0 && step < (int)hidden_.size())
    {
        hidden_[(size_t)step] = hidden;
        update();
    }
}

bool SetupWizardStepBar::IsHidden(int step) const
{
    return step >= 0 && step < (int)hidden_.size() && hidden_[(size_t)step];
}

void SetupWizardStepBar::SetCurrent(int step, int reached)
{
    current_ = step;
    reached_ = reached;
    update();
}

QSize SetupWizardStepBar::sizeHint() const
{
    return QSize(600, minimumSizeHint().height());
}

QSize SetupWizardStepBar::minimumSizeHint() const
{
    const int label = fontMetrics().height();
    return QSize((int)Visible().size() * 90, (int)std::ceil(kTop + 2.0 * kRadius + kLabelGap) + label + 6);
}

std::vector<int> SetupWizardStepBar::Visible() const
{
    std::vector<int> steps;
    for(int i = 0; i < (int)hidden_.size(); i++)
    {
        if(!hidden_[(size_t)i])
        {
            steps.push_back(i);
        }
    }
    return steps;
}

/* Steps share the width evenly, each centred in its own slot. */
QPointF SetupWizardStepBar::Centre(int slot, int slot_count) const
{
    const double w = (double)width() / std::max(1, slot_count);
    return QPointF(w * (slot + 0.5), kTop + kRadius);
}

int SetupWizardStepBar::StepAt(QPointF pixel) const
{
    const std::vector<int> steps = Visible();
    if(steps.empty())
    {
        return -1;
    }
    const int slot = std::clamp((int)(pixel.x() / ((double)width() / steps.size())), 0, (int)steps.size() - 1);
    return steps[(size_t)slot];
}

void SetupWizardStepBar::mousePressEvent(QMouseEvent* event)
{
    const int step = StepAt(event->position());
    if(event->button() == Qt::LeftButton && step >= 0 && step <= reached_ && step != current_)
    {
        emit StepClicked(step);
    }
}

void SetupWizardStepBar::mouseMoveEvent(QMouseEvent* event)
{
    const int step = StepAt(event->position());
    setCursor(step >= 0 && step <= reached_ && step != current_ ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void SetupWizardStepBar::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPalette& pal = palette();
    const QColor accent = PluginTheme::Accent(pal);
    const QColor on_accent = pal.color(QPalette::HighlightedText);
    const QColor text = pal.color(QPalette::WindowText);
    const QColor muted = PluginTheme::MutedText(pal);
    const QColor idle = pal.color(QPalette::Mid);
    const std::vector<int> steps = Visible();
    const int slot_count = (int)steps.size();

    /* The line joining them: coloured up to the current step. */
    for(int k = 0; k + 1 < slot_count; k++)
    {
        const QPointF a = Centre(k, slot_count);
        const QPointF b = Centre(k + 1, slot_count);
        p.setPen(QPen(steps[(size_t)k + 1] <= current_ ? accent : idle, 3.0, Qt::SolidLine, Qt::FlatCap));
        p.drawLine(QPointF(a.x() + kRadius + 4.0, a.y()), QPointF(b.x() - kRadius - 4.0, b.y()));
    }

    QFont bold = font();
    bold.setBold(true);
    for(int k = 0; k < slot_count; k++)
    {
        const int step = steps[(size_t)k];
        const QPointF c = Centre(k, slot_count);
        const bool done = step < current_;
        const bool here = step == current_;
        const bool open = step <= reached_;
        if(done || here)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(accent);
        }
        else
        {
            p.setPen(QPen(open ? accent : idle, 2.0));
            p.setBrush(pal.color(QPalette::Base));
        }
        p.drawEllipse(c, kRadius, kRadius);
        p.setBrush(Qt::NoBrush);
        if(done)
        {
            QPainterPath tick;
            tick.moveTo(c.x() - 6.0, c.y() + 0.5);
            tick.lineTo(c.x() - 1.5, c.y() + 5.0);
            tick.lineTo(c.x() + 6.5, c.y() - 4.5);
            p.setPen(QPen(on_accent, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(tick);
        }
        else
        {
            p.setFont(bold);
            p.setPen(here ? on_accent : open ? text : muted);
            p.drawText(QRectF(c.x() - kRadius, c.y() - kRadius, 2.0 * kRadius, 2.0 * kRadius), Qt::AlignCenter,
                       QString::number(k + 1));
        }
        p.setFont(here ? bold : font());
        p.setPen(here ? accent : open ? text : muted);
        const double w = (double)width() / std::max(1, slot_count);
        p.drawText(QRectF(c.x() - w * 0.5, c.y() + kRadius + kLabelGap, w, fontMetrics().height() + 4),
                   Qt::AlignHCenter | Qt::AlignTop, names_.value(step));
    }
}
