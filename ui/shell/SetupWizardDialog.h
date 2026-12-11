// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SETUPWIZARDDIALOG_H
#define SETUPWIZARDDIALOG_H

#include <QDialog>
#include <functional>
#include <string>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;
class QWidget;
class WallDistanceRow;
class LEDViewport3D;
class RGBControllerInterface;
class VirtualReferencePoint3D;
class DisplayPlane3D;
struct ControllerTransform;
#include <memory>
#include <QPointer>
#include "LEDPosition3D.h"

/* Setup wizard, stage 1a (Documentation/setup-wizard-plan.md): room, where you sit, screens.
   Everything is in millimetres in the room frame (origin front-left floor corner, +X right,
   +Y up, +Z towards the back wall; the front wall is the one you face at your screen).
   Nothing changes until Finish; the caller applies the result. */

struct SetupWizardScreen
{
    bool        use = true;
    std::string name;
    std::string capture_id;
    std::string capture_label;
    float       width_mm = 527.0f;
    float       height_mm = 296.0f;
    float       x_mm = 0.0f;  /* centre of the screen */
    float       y_mm = 0.0f;
    float       z_mm = 0.0f;
    float       yaw_deg = 0.0f;
};

/* An OpenRGB device placed by the wizard. Point: every LED at the centre (mouse, bulb).
   Grid: OpenRGB's matrix map spread over width x height (keyboard, panel). */
struct SetupWizardDevice
{
    /* Own layout: the LEDs where the device already has them, or where OpenRGB's zones put
       them (matrix maps, lines); only moved and turned. Point and Grid re-space the LEDs. */
    enum Shape { OWN_LAYOUT = 0, POINT = 1, GRID = 2 };
    /* KEEP_TURN (offered for placed devices) leaves the device turned as it is. */
    enum Facing { FACE_SEAT = 0, FACE_BACK_WALL, FACE_FRONT_WALL, FACE_LEFT_WALL, FACE_RIGHT_WALL,
                  FLAT_UP, FLAT_DOWN, KEEP_TURN };

    bool        use = false;
    bool        placed = false;     /* already in the scene: moved, not added again */
    int         ctrl_idx = -1;      /* index in OpenRGB's device list; -1 for a custom controller */
    int         custom_idx = -1;    /* index in the custom controller list */
    RGBControllerInterface* controller = nullptr; /* for the 3D view */
    std::string name;
    std::string in_custom;          /* custom controller holding this device's LEDs: not placed alone */
    int         led_count = 0;
    int         matrix_cols = 0;    /* largest matrix zone; 0 = no matrix, no grid shape */
    int         matrix_rows = 0;
    int         shape = OWN_LAYOUT;
    int         facing = FACE_SEAT;
    std::vector<LEDPosition3D> layout; /* own layout in grid units, around the device's middle */
    float       width_mm = 0.0f;    /* grid: first column to last */
    float       height_mm = 0.0f;   /* grid: first row to last */
    float       x_mm = 0.0f;        /* centre */
    float       y_mm = 0.0f;
    float       z_mm = 0.0f;
    float       rot_x = 0.0f;       /* worked out from facing by Result(); kept for KEEP_TURN */
    float       rot_y = 0.0f;
    float       rot_z = 0.0f;
};

/* An OpenRGB zone the wizard can lay out as a strip. */
struct SetupWizardZone
{
    RGBControllerInterface* controller = nullptr;
    int         ctrl_idx = -1;
    int         zone_idx = -1;
    std::string name;
    int         led_count = 0;
};

/* One point of a strip's path, in the two room axes of its surface: flat = x, z; front or
   back wall = x, y; left or right wall = z, y. */
struct SetupWizardStripCorner
{
    float a_mm = 0.0f;
    float b_mm = 0.0f;
    int   led = -1;  /* LED at this corner; -1 = worked out from the lengths */
};

/* A strip drawn as a path on one flat surface: the start (first LED), each bend, the end (last
   LED). LEDs are spread evenly between corners; the wizard never asks for LED density. */
struct SetupWizardStrip
{
    enum Surface { FLAT = 0, FRONT_WALL, BACK_WALL, LEFT_WALL, RIGHT_WALL };

    int         zone = -1;       /* index into SetupWizardState::zones */
    std::string name;
    int         surface = FLAT;
    float       plane_mm = 750.0f; /* where the surface is: flat = height, front/back = z, left/right = x */
    std::vector<SetupWizardStripCorner> corners;
};

struct SetupWizardPoint
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

/* Room position (mm) of one corner of the strip. */
SetupWizardPoint SetupWizardStripCornerPoint(const SetupWizardStrip& strip, const SetupWizardStripCorner& corner);
/* The LED at each corner: first 0, last led_count - 1, the rest as set or spread by length. */
std::vector<int> SetupWizardStripCornerLeds(const SetupWizardStrip& strip, int led_count);
/* Room position (mm) of each LED of the strip, LED 0 first. */
std::vector<SetupWizardPoint> SetupWizardStripLeds(const SetupWizardStrip& strip, int led_count);

struct SetupWizardState
{
    bool        new_room = false;      /* the room is only made when Finish is pressed */
    bool        devices_only = false;  /* "Add with wizard": just the Devices page */
    float       grid_scale_mm = 10.0f; /* mm per 3D unit, for the 3D view */
    std::string room_name;
    float width_mm = 3000.0f;   /* left wall to right wall */
    float depth_mm = 3000.0f;   /* front wall to back wall */
    float height_mm = 2500.0f;  /* floor to ceiling */
    float seat_x_mm = 1500.0f;  /* your head when sitting */
    float seat_y_mm = 1150.0f;
    float seat_z_mm = 900.0f;
    std::vector<SetupWizardScreen> screens;
    std::vector<SetupWizardDevice> devices;
    std::vector<SetupWizardZone>   zones;
    std::vector<SetupWizardStrip>  strips;
};

class SetupWizardDialog : public QDialog
{
    Q_OBJECT

public:
    /* fill_capture(combo, preferred_source_id): fills a screen-capture combo (host's list). */
    SetupWizardDialog(const SetupWizardState& start,
                      std::function<void(QComboBox*, const std::string&)> fill_capture,
                      std::function<std::string(const QComboBox*)> capture_id_of,
                      std::function<std::string(const QComboBox*)> capture_label_of,
                      QWidget* parent = nullptr);
    ~SetupWizardDialog() override;

    SetupWizardState Result() const;

    /* light(ctrl, zone, led): zone -1 = whole device as a rainbow, first LED to last; led -1 =
       that zone as a rainbow; else that one LED white on the dimmed zone. Every other LED dark.
       ctrl -1 puts everything back. Steady colours only, never blinking. */
    void SetLight(std::function<void(int, int, int)> light) { light_ = std::move(light); }

    /* The one button whose light is showing is checked; pressing another hands it over. */
    void Light(class QPushButton* owner, bool on, int ctrl, int zone, int led);
    float RoomWidth() const;
    float RoomDepth() const;
    float RoomHeight() const;
    const std::vector<SetupWizardZone>& Zones() const { return state_.zones; }
    /* A wall-distance row; axis 0 = side to side, 1 = height, 2 = front to back. Its slider spans the room. */
    WallDistanceRow* MakeWallRow(int axis, QWidget* parent);
    void UpdateSketch();

protected:
    void done(int result) override;
    void showEvent(class QShowEvent* event) override;
    void hideEvent(class QHideEvent* event) override;

private:
    enum Page { PAGE_ROOM = 0, PAGE_SEAT, PAGE_SCREENS, PAGE_DEVICES, PAGE_STRIPS, PAGE_FINISH };
    void GoTo(int page);
    QWidget* BuildRoomPage();
    QWidget* BuildSeatPage();
    QWidget* BuildScreensPage();
    QWidget* BuildDevicesPage();
    QWidget* BuildStripsPage();
    void     AddStripEditor(const SetupWizardStrip& strip);
    QWidget* BuildFinishPage();
    void RefreshSummary();

    SetupWizardState state_;
    std::function<void(QComboBox*, const std::string&)> fill_capture_;
    std::function<std::string(const QComboBox*)> capture_id_of_;
    std::function<std::string(const QComboBox*)> capture_label_of_;

    class SetupWizardStepBar* steps_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QPushButton*    back_ = nullptr;
    QPushButton*    next_ = nullptr;
    /* Live 3D view of what is entered so far; owns its own copies, nothing in the scene changes. */
    void FrameRoom();
    LEDViewport3D*  view_ = nullptr;
    std::vector<std::unique_ptr<ControllerTransform>>     view_items_;
    std::vector<std::unique_ptr<VirtualReferencePoint3D>> view_points_;
    std::vector<std::unique_ptr<DisplayPlane3D>>          view_planes_;
    float           framed_size_[3] = {0.0f, 0.0f, 0.0f};

    QDoubleSpinBox* room_w_ = nullptr;
    QDoubleSpinBox* room_d_ = nullptr;
    QDoubleSpinBox* room_h_ = nullptr;

    WallDistanceRow* seat_side_ = nullptr;
    WallDistanceRow* seat_depth_ = nullptr;
    WallDistanceRow* seat_height_ = nullptr;

    struct ScreenUi
    {
        class QCheckBox* use = nullptr;
        QComboBox*       capture = nullptr;
        QDoubleSpinBox*  width = nullptr;
        QDoubleSpinBox*  height = nullptr;
        WallDistanceRow* side = nullptr;
        WallDistanceRow* depth = nullptr;
        WallDistanceRow* up = nullptr;
        QDoubleSpinBox*  turn = nullptr;     /* yaw in degrees; 0 = face straight back into the room */
        std::string      name;
    };
    std::vector<ScreenUi> screen_ui_;

    struct DeviceUi
    {
        class QCheckBox*   use = nullptr;
        class QPushButton* identify = nullptr;
        QComboBox*         shape = nullptr;
        QComboBox*         facing = nullptr;
        QWidget*           grid_size = nullptr;
        QDoubleSpinBox*    width = nullptr;
        QDoubleSpinBox*    height = nullptr;
        WallDistanceRow*   side = nullptr;
        WallDistanceRow*   depth = nullptr;
        WallDistanceRow*   up = nullptr;
    };
    std::vector<DeviceUi> device_ui_;
    std::vector<class StripEditor*> strip_editors_;
    class QVBoxLayout* strips_layout_ = nullptr;
    std::function<void(int, int, int)> light_;
    class QPushButton* light_owner_ = nullptr;
    int first_page_ = 0;
    void UpdateWallRows();
    std::vector<std::pair<QPointer<QWidget>, int>> wall_rows_;
    int reached_ = 0;               /* furthest step so far: the 3D view shows up to here */
    QLabel* summary_ = nullptr;
};

#endif
