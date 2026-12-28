// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "PluginCardSection.h"

class PluginSegmentButton;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSlider;
class QPushButton;
class QWidget;

/** "Placement" in the layer card (Documentation/UI-Cards.md). First a choice: the layer lights the
    whole room, or a box in the room. For a box: its centre (left-right, height, front-back from the
    room's front-left floor corner), size and rotation in cm and degrees, kept in step with the box
    in the 3D view, plus quick spots and a fit round the lights. */
class EffectPlacementSection : public PluginCardSection
{
    Q_OBJECT

public:
    struct Box
    {
        double x_cm = 0, y_cm = 0, z_cm = 0;      /* centre, from the room's min corner; Y is up */
        double w_cm = 0, h_cm = 0, d_cm = 0;      /* full size along X, Y, Z */
        double yaw = 0, pitch = 0, roll = 0;      /* degrees */
    };

    explicit EffectPlacementSection(QWidget* parent = nullptr);

    /** Shows the box without emitting boxEdited. fills_room: the layer covers the whole room. */
    void setBox(const Box& box, bool fills_room);
    Box box() const;
    /** Hide the box rows and buttons for effects that don't use a volume (Screen Mirror). */
    void setVolumeControlsVisible(bool visible);
    /** Room size in cm: the sliders run wall to wall (typing can go past). */
    void setRoomSize(double width_cm, double height_cm, double depth_cm);

    /** Which three sliders show: the same as the 3D gizmo's move / scale / rotate tool. */
    enum Tool { Move = 0, Size = 1, Turn = 2 };
    void setTool(Tool tool);
    Tool tool() const { return tool_; }

signals:
    void boxEdited();
    void fillRoomRequested();
    void placeBoxRequested();
    void fitToZoneRequested();
    /** The user picked Move, Size or Turn. */
    void toolChanged(int tool);

private:
    void putInQuickSpot(int spot);
    void showQuickSpot();
    Box quickSpotBox(int spot) const;

    QComboBox* quick_spot_ = nullptr;
    double room_cm_[3] = {100.0, 100.0, 100.0};
    void updateSummary();

    QWidget* volume_rows_ = nullptr;
    QDoubleSpinBox* pos_[3] = {};
    QDoubleSpinBox* size_[3] = {};
    QDoubleSpinBox* rot_[3] = {};
    QSlider* pos_slider_[3] = {};
    QSlider* size_slider_[3] = {};
    QSlider* rot_slider_[3] = {};
    QWidget* pages_[3] = {};
    PluginSegmentButton* tool_buttons_[3] = {};
    Tool tool_ = Move;
    PluginSegmentButton* whole_room_ = nullptr;
    PluginSegmentButton* in_box_ = nullptr;
    QWidget* box_rows_ = nullptr;
    QLabel* room_hint_ = nullptr;
    QPushButton* fit_zone_ = nullptr;
    bool fills_room_ = true;
    bool volume_visible_ = true;
};
