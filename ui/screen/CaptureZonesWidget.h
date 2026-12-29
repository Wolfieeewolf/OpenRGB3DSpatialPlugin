// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef CAPTUREZONESWIDGET_H
#define CAPTUREZONESWIDGET_H

#include "Screens.h"

#include <QWidget>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

/** A display's picture with the zones the lights use drawn on top, to click, drag and resize. */
class CaptureZonesWidget : public QWidget
{
    Q_OBJECT

public:
    explicit CaptureZonesWidget(QWidget* parent = nullptr);

    /** Whose zones, by the name of its display plane; null for none. */
    void SetDisplay(Screens::Display* display, const std::string& plane_name);
    bool CanAddZone() const;
    bool CanRemoveZone() const;
    void AddZone();
    /** The selected one, else the last. */
    void RemoveZone();

signals:
    void edited();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    /** Right-click, or the menu key. */
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    enum class Grip { None, TopLeft, TopRight, BottomRight, BottomLeft, Move };
    static constexpr Grip kCorners[] = {Grip::TopLeft, Grip::TopRight, Grip::BottomRight, Grip::BottomLeft};

    std::vector<CaptureZone>& Zones() const { return display_->zones; }
    bool HasSelection() const { return display_ && selected_ >= 0 && selected_ < (int)Zones().size(); }
    void ZonesChanged();
    /** What the display shows, when that is wanted. */
    std::shared_ptr<CapturedFrame> LiveFrame() const;
    /** The biggest rectangle of the display's shape that fits. */
    QRect PictureRect() const;
    QRect ZoneRect(int index) const;
    /** 0..1 in the picture, v up. */
    QPointF InPicture(const QPoint& pos) const;
    static QRect CornerRect(const QRect& zone, Grip corner);
    static Grip CornerAt(const QRect& zone, const QPoint& pos);
    /** The one on top there, or -1. */
    int ZoneAt(const QPoint& pos) const;

    Screens::Display* display_ = nullptr;
    std::string plane_name_;
    std::uint64_t shown_frame_id_ = 0;
    int selected_ = -1;
    bool dragging_ = false;
    Grip grip_ = Grip::None; /* held, or under the mouse */
    QPointF drag_from_;
    CaptureZone drag_zone_;
};

#endif
