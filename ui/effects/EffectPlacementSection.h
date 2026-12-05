// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "PluginCardSection.h"

class QDoubleSpinBox;
class QPushButton;
class QWidget;

/** "Placement" in the layer card (Documentation/UI-Cards.md). First a choice: the layer lights the
    whole room, or a box in the room. For a box: its centre (left-right, height, front-back from the
    room's front-left floor corner), size and rotation in cm and degrees, kept in step with the box
    in the 3D view, plus Fit to zone. */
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

signals:
    void boxEdited();
    void fillRoomRequested();
    void placeBoxRequested();
    void fitToZoneRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void updateSummary();

    QWidget* volume_rows_ = nullptr;
    QDoubleSpinBox* pos_[3] = {};
    QDoubleSpinBox* size_[3] = {};
    QDoubleSpinBox* rot_[3] = {};
    QPushButton* whole_room_ = nullptr;
    QPushButton* in_box_ = nullptr;
    QWidget* box_rows_ = nullptr;
    class QLabel* room_hint_ = nullptr;
    QPushButton* fit_zone_ = nullptr;
    bool fills_room_ = true;
    bool volume_visible_ = true;
};
