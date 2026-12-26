// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionCurveBar.h"

#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

ActionCurveBar::ActionCurveBar(QWidget* parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setMinimumHeight(72);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setToolTip(QStringLiteral(
        "Drag points to adjust · double-click empty space to add a point · double-click a point to remove.\n"
        "Keys: Left / Right pick a point, Up / Down change it, Shift+Left / Right move it, Insert adds one, "
        "Delete removes it. Right-click for the menu."));
    connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        showContextMenu(pos);
    });
    points_ = {{0.0f, 1.0f}, {1.0f, 1.0f}};
}

void ActionCurveBar::setPoints(std::vector<Action::CurvePoint> points)
{
    const size_t count = points_.size();
    points_ = std::move(points);
    drag_index_ = -1;
    ensureEndpoints();
    if(points_.size() != count)
    {
        selected_index_ = -1;
    }
    update();
}

QSize ActionCurveBar::sizeHint() const
{
    return QSize(220, 72);
}

QSize ActionCurveBar::minimumSizeHint() const
{
    return QSize(120, 56);
}

QRect ActionCurveBar::plotRect() const
{
    return QRect(8, 6, width() - 16, height() - 12);
}

float ActionCurveBar::xToPos(int x) const
{
    const QRect pr = plotRect();
    if(pr.width() <= 1)
    {
        return 0.0f;
    }
    return std::clamp((float)(x - pr.left()) / (float)pr.width(), 0.0f, 1.0f);
}

float ActionCurveBar::yToValue(int y) const
{
    const QRect pr = plotRect();
    if(pr.height() <= 1)
    {
        return 1.0f;
    }
    return std::clamp(1.0f - (float)(y - pr.top()) / (float)pr.height(), 0.0f, 1.0f);
}

int ActionCurveBar::posToX(float pos) const
{
    const QRect pr = plotRect();
    return pr.left() + (int)std::lround(std::clamp(pos, 0.0f, 1.0f) * pr.width());
}

int ActionCurveBar::valueToY(float value) const
{
    const QRect pr = plotRect();
    return pr.top() + (int)std::lround((1.0f - std::clamp(value, 0.0f, 1.0f)) * pr.height());
}

void ActionCurveBar::sortPoints()
{
    std::sort(points_.begin(), points_.end(),
              [](const Action::CurvePoint& a, const Action::CurvePoint& b) {
                  return a.pos < b.pos;
              });
}

void ActionCurveBar::ensureEndpoints()
{
    if(points_.empty())
    {
        points_ = {{0.0f, 1.0f}, {1.0f, 1.0f}};
        return;
    }
    sortPoints();
    if(points_.front().pos > 0.001f)
    {
        points_.insert(points_.begin(), {0.0f, points_.front().value});
    }
    else
    {
        points_.front().pos = 0.0f;
    }
    if(points_.back().pos < 0.999f)
    {
        points_.push_back({1.0f, points_.back().value});
    }
    else
    {
        points_.back().pos = 1.0f;
    }
}

int ActionCurveBar::hitTestPoint(const QPoint& pos) const
{
    for(int i = 0; i < (int)points_.size(); ++i)
    {
        const int x = posToX(points_[(size_t)i].pos);
        const int y = valueToY(points_[(size_t)i].value);
        if(QRect(x - 6, y - 6, 12, 12).contains(pos))
        {
            return i;
        }
    }
    return -1;
}

void ActionCurveBar::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRect pr = plotRect();
    p.fillRect(pr, QColor(28, 28, 32));
    p.setPen(QColor(55, 55, 62));
    p.drawRect(pr.adjusted(0, 0, -1, -1));

    if(points_.size() >= 2)
    {
        QPolygonF poly;
        poly << QPointF(pr.left(), pr.bottom());
        for(const Action::CurvePoint& pt : points_)
        {
            poly << QPointF(posToX(pt.pos), valueToY(pt.value));
        }
        poly << QPointF(pr.right(), pr.bottom());
        p.setBrush(QColor(80, 140, 220, 50));
        p.setPen(Qt::NoPen);
        p.drawPolygon(poly);

        QPolygon line;
        for(const Action::CurvePoint& pt : points_)
        {
            line << QPoint(posToX(pt.pos), valueToY(pt.value));
        }
        p.setPen(QPen(QColor(180, 210, 255), 2));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(line);
    }

    for(int i = 0; i < (int)points_.size(); ++i)
    {
        const int x = posToX(points_[(size_t)i].pos);
        const int y = valueToY(points_[(size_t)i].value);
        const bool active = (i == drag_index_ || i == selected_index_);
        p.setBrush(active ? QColor(255, 220, 80) : QColor(230, 230, 240));
        p.setPen(QPen(QColor(20, 20, 24), 1));
        p.drawEllipse(QPoint(x, y), 5, 5);
    }
}

void ActionCurveBar::mousePressEvent(QMouseEvent* event)
{
    if(event->button() != Qt::LeftButton)
    {
        return;
    }
    setFocus(Qt::MouseFocusReason);
    drag_index_ = hitTestPoint(event->position().toPoint());
    selected_index_ = drag_index_;
    if(drag_index_ >= 0)
    {
        setCursor(Qt::ClosedHandCursor);
    }
    update();
}

void ActionCurveBar::mouseMoveEvent(QMouseEvent* event)
{
    const QPoint pt = event->position().toPoint();
    if(drag_index_ < 0 || !(event->buttons() & Qt::LeftButton))
    {
        setCursor(hitTestPoint(pt) >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
        return;
    }
    Action::CurvePoint& cp = points_[(size_t)drag_index_];
    cp.value = yToValue(pt.y());
    // Keep endpoints pinned to 0/1 on the time axis so the curve always spans the clip.
    if(drag_index_ == 0)
    {
        cp.pos = 0.0f;
    }
    else if(drag_index_ == (int)points_.size() - 1)
    {
        cp.pos = 1.0f;
    }
    else
    {
        cp.pos = std::clamp(xToPos(pt.x()), points_[(size_t)drag_index_ - 1].pos, points_[(size_t)drag_index_ + 1].pos);
    }
    update();
}

void ActionCurveBar::mouseReleaseEvent(QMouseEvent* event)
{
    if(event->button() != Qt::LeftButton)
    {
        return;
    }
    const bool was = drag_index_ >= 0;
    drag_index_ = -1;
    unsetCursor();
    if(was)
    {
        emit pointsChanged();
        update();
    }
}

bool ActionCurveBar::canRemove(int index) const
{
    return index > 0 && index < (int)points_.size() - 1;
}

void ActionCurveBar::removePoint(int index)
{
    if(canRemove(index))
    {
        points_.erase(points_.begin() + index);
        selected_index_ = -1;
        emit pointsChanged();
        update();
    }
}

void ActionCurveBar::addPoint(float pos, float value)
{
    const std::vector<Action::CurvePoint>::iterator at =
        std::find_if(points_.begin() + 1, points_.end() - 1, [pos](const Action::CurvePoint& p) { return p.pos > pos; });
    selected_index_ = (int)(points_.insert(at, {pos, value}) - points_.begin());
    emit pointsChanged();
    update();
}

void ActionCurveBar::mouseDoubleClickEvent(QMouseEvent* event)
{
    if(event->button() != Qt::LeftButton)
    {
        return;
    }
    const QPoint pt = event->position().toPoint();
    const int hit = hitTestPoint(pt);
    if(hit >= 0)
    {
        drag_index_ = -1;
        removePoint(hit);
    }
    else if(plotRect().contains(pt))
    {
        addPoint(xToPos(pt.x()), yToValue(pt.y()));
    }
}

void ActionCurveBar::keyPressEvent(QKeyEvent* event)
{
    const int last = (int)points_.size() - 1;
    const int key = event->key();
    const bool sideways = key == Qt::Key_Left || key == Qt::Key_Right;
    const float step = key == Qt::Key_Left || key == Qt::Key_Down ? -1.0f : 1.0f;
    if(key == Qt::Key_Delete || key == Qt::Key_Backspace)
    {
        removePoint(selected_index_);
    }
    else if(key == Qt::Key_Insert)
    {
        /* Halfway to the next point, on the line. */
        const int from = std::clamp(selected_index_, 0, last - 1);
        const Action::CurvePoint a = points_[(size_t)from];
        const Action::CurvePoint b = points_[(size_t)from + 1];
        addPoint((a.pos + b.pos) * 0.5f, (a.value + b.value) * 0.5f);
    }
    else if(sideways && !(event->modifiers() & Qt::ShiftModifier))
    {
        selected_index_ = std::clamp(selected_index_ + (int)step, 0, last);
        update();
    }
    else if(selected_index_ >= 0 && (sideways || key == Qt::Key_Up || key == Qt::Key_Down))
    {
        Action::CurvePoint& point = points_[(size_t)selected_index_];
        if(!sideways)
        {
            point.value = std::clamp(point.value + step * 0.05f, 0.0f, 1.0f);
        }
        else if(canRemove(selected_index_))
        {
            point.pos = std::clamp(point.pos + step * 0.01f, points_[(size_t)selected_index_ - 1].pos,
                                   points_[(size_t)selected_index_ + 1].pos);
        }
        emit pointsChanged();
        update();
    }
    else
    {
        QWidget::keyPressEvent(event);
    }
}

void ActionCurveBar::showContextMenu(const QPoint& pos)
{
    const int hit = hitTestPoint(pos);
    if(hit >= 0)
    {
        selected_index_ = hit;
        update();
    }
    QMenu menu(this);
    QAction* remove_act = menu.addAction(QStringLiteral("Remove point\tDel"));
    remove_act->setEnabled(canRemove(selected_index_));
    menu.addSeparator();
    QAction* reset_act = menu.addAction(QStringLiteral("Reset to flat"));
    QAction* chosen = menu.exec(mapToGlobal(pos));
    if(chosen == remove_act)
    {
        removePoint(selected_index_);
    }
    else if(chosen == reset_act)
    {
        points_ = {{0.0f, 1.0f}, {1.0f, 1.0f}};
        selected_index_ = -1;
        drag_index_ = -1;
        emit pointsChanged();
        update();
    }
}
