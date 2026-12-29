// SPDX-License-Identifier: GPL-2.0-or-later

#include "CaptureZonesWidget.h"
#include "DisplayPlane3D.h"

#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>

#include <algorithm>

CaptureZonesWidget::CaptureZonesWidget(QWidget* parent)
    : QWidget(parent)
{
    setMinimumHeight(200);
    setMaximumHeight(300);
    setToolTip(tr("Click a zone to select it. Drag corners to resize, drag the zone to move.\n"
                  "Add: + button, Insert / +, or right-click \u2192 Add zone.\n"
                  "Remove: \u2212 button, Delete / Backspace, or right-click \u2192 Remove zone "
                  "(at least one zone must remain)."));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);

    QTimer* const timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this]() {
        const std::shared_ptr<CapturedFrame> frame = isVisible() ? LiveFrame() : nullptr;
        const std::uint64_t frame_id = frame ? frame->frame_id : 0;
        if(frame_id != shown_frame_id_)
        {
            shown_frame_id_ = frame_id;
            update();
        }
    });
    timer->start(kScreenPreviewTimerMs);
}

void CaptureZonesWidget::SetDisplay(Screens::Display* display, const std::string& plane_name)
{
    if(plane_name != plane_name_)
    {
        selected_ = -1;
        dragging_ = false;
        grip_     = Grip::None;
    }
    display_    = display;
    plane_name_ = plane_name;
    update();
}

bool CaptureZonesWidget::CanAddZone() const
{
    return display_ && Zones().size() < Screens::kMostZones;
}

bool CaptureZonesWidget::CanRemoveZone() const
{
    return display_ && Zones().size() > 1;
}

void CaptureZonesWidget::ZonesChanged()
{
    update();
    emit edited();
}

std::shared_ptr<CapturedFrame> CaptureZonesWidget::LiveFrame() const
{
    const DisplayPlane3D* const plane =
        display_ && display_->preview && !display_->test_picture ? Screens::PlaneNamed(plane_name_) : nullptr;
    return plane && !plane->GetCaptureSourceId().empty()
        ? ScreenCaptureManager::Instance().GetLatestFrame(plane->GetCaptureSourceId()) : nullptr;
}

static QRect PartOf(const QRect& picture, float u_min, float u_max, float v_min, float v_max)
{
    const int left = picture.left() + (int)(picture.width() * u_min);
    const int top = picture.top() + (int)(picture.height() * (1.0f - v_max));
    return QRect(left, top, picture.left() + (int)(picture.width() * u_max) - left,
                 picture.top() + (int)(picture.height() * (1.0f - v_min)) - top);
}

QRect CaptureZonesWidget::PictureRect() const
{
    const DisplayPlane3D* const plane = Screens::PlaneNamed(plane_name_);
    const QSizeF shape = plane && plane->GetWidthMM() > 0.0f && plane->GetHeightMM() > 0.0f
        ? QSizeF(plane->GetWidthMM(), plane->GetHeightMM()) : QSizeF(16.0, 9.0);
    const QRect room = rect().adjusted(2, 2, -2, -2);
    QRect picture(QPoint(), shape.scaled(room.size(), Qt::KeepAspectRatio).toSize());
    picture.moveCenter(room.center());
    return picture;
}

QRect CaptureZonesWidget::ZoneRect(int index) const
{
    const CaptureZone& zone = Zones()[(size_t)index];
    return PartOf(PictureRect(), zone.u_min, zone.u_max, zone.v_min, zone.v_max);
}

QPointF CaptureZonesWidget::InPicture(const QPoint& pos) const
{
    const QRect picture = PictureRect();
    return QPointF(std::clamp((double)(pos.x() - picture.left()) / std::max(1, picture.width()), 0.0, 1.0),
                   1.0 - std::clamp((double)(pos.y() - picture.top()) / std::max(1, picture.height()), 0.0, 1.0));
}

QRect CaptureZonesWidget::CornerRect(const QRect& zone, Grip corner)
{
    constexpr int kSize = 10;
    const bool right = corner == Grip::TopRight || corner == Grip::BottomRight;
    const bool bottom = corner == Grip::BottomLeft || corner == Grip::BottomRight;
    return QRect(zone.left() + (right ? zone.width() : 0) - kSize / 2,
                 zone.top() + (bottom ? zone.height() : 0) - kSize / 2, kSize, kSize);
}

CaptureZonesWidget::Grip CaptureZonesWidget::CornerAt(const QRect& zone, const QPoint& pos)
{
    for(const Grip corner : kCorners)
    {
        if(CornerRect(zone, corner).contains(pos))
        {
            return corner;
        }
    }
    return Grip::None;
}

int CaptureZonesWidget::ZoneAt(const QPoint& pos) const
{
    for(int i = display_ ? (int)Zones().size() - 1 : -1; i >= 0; --i)
    {
        if(Zones()[(size_t)i].enabled && ZoneRect(i).contains(pos))
        {
            return i;
        }
    }
    return -1;
}

void CaptureZonesWidget::AddZone()
{
    if(!CanAddZone())
    {
        return;
    }
    CaptureZone zone;
    zone.u_min = zone.v_min = 0.4f;
    zone.u_max = zone.v_max = 0.6f;
    zone.name  = "Zone " + std::to_string(Zones().size() + 1);
    Zones().push_back(zone);
    selected_ = (int)Zones().size() - 1;
    ZonesChanged();
}

void CaptureZonesWidget::RemoveZone()
{
    if(!CanRemoveZone())
    {
        return;
    }
    const int last = (int)Zones().size() - 1;
    Zones().erase(Zones().begin() + (HasSelection() ? selected_ : last));
    selected_ = std::min(selected_, last - 1);
    grip_ = Grip::None;
    dragging_ = false;
    ZonesChanged();
}

void CaptureZonesWidget::paintEvent(QPaintEvent*)
{
    const QRect picture = PictureRect();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(100, 100, 100), 2));
    painter.setBrush(QColor(30, 30, 30));
    painter.drawRect(picture);
    if(!display_)
    {
        return;
    }

    if(display_->test_picture)
    {
        painter.drawImage(picture, Screens::TestPicture());
    }
    else if(const std::shared_ptr<CapturedFrame> frame = LiveFrame())
    {
        painter.drawImage(picture, QImage(frame->data.data(), frame->width, frame->height, frame->width * 4,
                                          QImage::Format_RGBA8888));
        painter.setPen(QPen(QColor(255, 255, 0), 2, Qt::DashLine));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(PartOf(picture, display_->bar_left / 100.0f, 1.0f - display_->bar_right / 100.0f,
                                display_->bar_bottom / 100.0f, 1.0f - display_->bar_top / 100.0f));
    }

    for(int i = 0; i < (int)Zones().size(); ++i)
    {
        if(!Zones()[(size_t)i].enabled)
        {
            continue;
        }
        const bool selected = i == selected_;
        const QRect zone = ZoneRect(i);
        painter.setPen(QPen(selected ? QColor(0, 255, 200) : QColor(0, 200, 255), selected ? 3 : 2));
        painter.setBrush(selected ? QColor(0, 255, 200, 150) : QColor(0, 200, 255, 120));
        painter.drawRect(zone);
        if(!selected)
        {
            continue;
        }
        for(const Grip corner : kCorners)
        {
            const bool lit = grip_ == corner;
            painter.setPen(QPen(lit ? QColor(255, 255, 255) : QColor(0, 150, 200), 2));
            painter.setBrush(lit ? QColor(150, 255, 255) : QColor(100, 200, 255));
            painter.drawEllipse(CornerRect(zone, corner));
        }
    }
}

void CaptureZonesWidget::mousePressEvent(QMouseEvent* event)
{
    if(event->button() != Qt::LeftButton)
    {
        return;
    }
    const QPoint pos = event->position().toPoint();
    grip_ = Grip::None;
    if(HasSelection())
    {
        grip_ = CornerAt(ZoneRect(selected_), pos);
    }
    if(grip_ == Grip::None)
    {
        selected_ = ZoneAt(pos);
        grip_ = selected_ >= 0 ? Grip::Move : Grip::None;
    }
    dragging_ = grip_ != Grip::None;
    if(dragging_)
    {
        drag_from_ = InPicture(pos);
        drag_zone_ = Zones()[(size_t)selected_];
    }
    update();
}

void CaptureZonesWidget::mouseMoveEvent(QMouseEvent* event)
{
    const QPoint pos = event->position().toPoint();
    if(!dragging_)
    {
        const Grip over = HasSelection() ? CornerAt(ZoneRect(selected_), pos) : Grip::None;
        if(over != grip_)
        {
            grip_ = over;
            update();
        }
        return;
    }
    if(!HasSelection())
    {
        dragging_ = false;
        return;
    }

    constexpr float kMinSize = 0.01f;
    const QPointF at = InPicture(pos);
    const float du = (float)(at.x() - drag_from_.x());
    const float dv = (float)(at.y() - drag_from_.y());
    CaptureZone zone = drag_zone_;
    if(grip_ == Grip::Move)
    {
        const float move_u = std::clamp(du, -zone.u_min, 1.0f - zone.u_max);
        const float move_v = std::clamp(dv, -zone.v_min, 1.0f - zone.v_max);
        zone.u_min += move_u;
        zone.u_max += move_u;
        zone.v_min += move_v;
        zone.v_max += move_v;
    }
    else
    {
        if(grip_ == Grip::TopLeft || grip_ == Grip::BottomLeft)
        {
            zone.u_min = std::clamp(zone.u_min + du, 0.0f, std::max(0.0f, zone.u_max - kMinSize));
        }
        else
        {
            zone.u_max = std::clamp(zone.u_max + du, std::min(1.0f, zone.u_min + kMinSize), 1.0f);
        }
        if(grip_ == Grip::BottomLeft || grip_ == Grip::BottomRight)
        {
            zone.v_min = std::clamp(zone.v_min + dv, 0.0f, std::max(0.0f, zone.v_max - kMinSize));
        }
        else
        {
            zone.v_max = std::clamp(zone.v_max + dv, std::min(1.0f, zone.v_min + kMinSize), 1.0f);
        }
    }
    Zones()[(size_t)selected_] = zone;
    ZonesChanged();
}

void CaptureZonesWidget::mouseReleaseEvent(QMouseEvent*)
{
    dragging_ = false;
    grip_ = Grip::None;
    update();
}

void CaptureZonesWidget::keyPressEvent(QKeyEvent* event)
{
    switch(event->key())
    {
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
        RemoveZone();
        return;
    case Qt::Key_Insert:
    case Qt::Key_Plus:
    case Qt::Key_Equal:
        AddZone();
        return;
    default:
        QWidget::keyPressEvent(event);
    }
}

void CaptureZonesWidget::contextMenuEvent(QContextMenuEvent* event)
{
    const bool by_mouse = event->reason() == QContextMenuEvent::Mouse;
    if(by_mouse && ZoneAt(event->pos()) >= 0)
    {
        selected_ = ZoneAt(event->pos());
        update();
    }
    QMenu menu(this);
    QAction* const add = menu.addAction(tr("Add zone"));
    add->setEnabled(CanAddZone());
    QAction* const remove = menu.addAction(tr("Remove zone"));
    remove->setEnabled(CanRemoveZone() && HasSelection());
    QAction* const chosen = menu.exec(by_mouse ? event->globalPos() : mapToGlobal(PictureRect().center()));
    if(chosen == add)
    {
        AddZone();
    }
    else if(chosen == remove)
    {
        RemoveZone();
    }
}
