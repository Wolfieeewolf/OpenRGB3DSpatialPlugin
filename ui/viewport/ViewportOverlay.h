// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QObject>

class LEDViewport3D;
class QAbstractButton;
class QLabel;
class QWidget;

/** Small tools laid over the 3D view (Documentation/UI-Cards.md), in place of a paragraph of help:
    a gizmo tool strip on the left (Move / Turn / Size / Skew / Free move, Grid snap), view buttons
    on the right (Frame selection, Reset view, Keys and mouse), a keys card the keyboard button opens,
    and one hint line at the bottom. Each part can be hidden. Painted from the host palette. */
class ViewportOverlay : public QObject
{
public:
    explicit ViewportOverlay(LEDViewport3D* viewport);

    void setToolStripVisible(bool visible);
    void setViewButtonsVisible(bool visible);
    void setHintVisible(bool visible);
    bool toolStripVisible() const { return tools_wanted_; }
    bool viewButtonsVisible() const { return view_wanted_; }
    bool hintVisible() const { return hint_wanted_; }

    /** The viewport changed tool or snap (keys, card buttons): light the matching button. */
    void syncState();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void place();

    LEDViewport3D*   viewport_ = nullptr;
    QWidget*         tools_ = nullptr;
    QWidget*         view_ = nullptr;
    QWidget*         keys_ = nullptr;
    QLabel*          hint_ = nullptr;
    QAbstractButton* tool_buttons_[5] = {};
    QAbstractButton* snap_button_ = nullptr;
    QAbstractButton* keys_button_ = nullptr;
    bool             tools_wanted_ = true;
    bool             view_wanted_ = true;
    bool             hint_wanted_ = true;
};
