// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "Action.h"
#include <QWidget>
#include <vector>

/** Editable multi-stop colour gradient. */
class ActionGradientBar : public QWidget
{
    Q_OBJECT

public:
    explicit ActionGradientBar(QWidget* parent = nullptr);

    void setStops(std::vector<Action::GradientStop> stops);
    const std::vector<Action::GradientStop>& stops() const { return stops_; }
    bool isDragging() const { return drag_index_ >= 0; }

signals:
    void stopsChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

private:
    int hitTestStop(const QPoint& pos) const;
    int nearestStop(const QPoint& pos) const;
    float xToPos(int x) const;
    int posToX(float pos) const;
    QRect barRect() const;
    void sortStops();
    void editStopColor(int index);
    void addStop(float pos);
    void moveStop(int index, float pos);
    void removeStopAt(int index);
    void showStopContextMenu(const QPoint& local_pos);
    int selectedStopIndex() const;

    std::vector<Action::GradientStop> stops_;
    int drag_index_ = -1;
    int selected_stop_index_ = -1;
    int bar_h_ = 18;
    int marker_h_ = 12;
};
