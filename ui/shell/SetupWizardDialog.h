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
class QListWidget;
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
    enum Shape { POINT = 0, GRID = 1 };
    enum Facing { FACE_SEAT = 0, FACE_BACK_WALL, FACE_FRONT_WALL, FACE_LEFT_WALL, FACE_RIGHT_WALL,
                  FLAT_UP, FLAT_DOWN };

    bool        use = false;
    bool        placed = false;     /* already in the scene: moved, not added again */
    int         ctrl_idx = -1;      /* index in OpenRGB's device list */
    RGBControllerInterface* controller = nullptr; /* for the 3D view */
    std::string name;
    int         led_count = 0;
    int         matrix_cols = 0;    /* largest matrix zone; 0 = no matrix, point only */
    int         matrix_rows = 0;
    int         shape = POINT;
    int         facing = FACE_SEAT;
    float       width_mm = 0.0f;    /* grid: first column to last */
    float       height_mm = 0.0f;   /* grid: first row to last */
    float       x_mm = 0.0f;        /* centre */
    float       y_mm = 0.0f;
    float       z_mm = 0.0f;
    float       rot_x = 0.0f;       /* worked out from facing by Result() */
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

/* One straight piece of a strip, ending at a bend (or the last LED). */
struct SetupWizardStripRun
{
    enum Direction { RIGHT = 0, LEFT, BACK, FRONT, UP, DOWN };
    int   direction = RIGHT;
    float length_mm = 1000.0f;
    int   end_led = 0;           /* LED at the end of this run (zone LED index) */
};

/* A strip: first LED measured to three walls, then straight runs. LEDs are spread evenly
   along each run; the wizard never asks for LED density. */
struct SetupWizardStrip
{
    int         zone = -1;       /* index into SetupWizardState::zones */
    std::string name;
    float       x_mm = 0.0f;     /* first LED */
    float       y_mm = 0.0f;
    float       z_mm = 0.0f;
    std::vector<SetupWizardStripRun> runs;
};

struct SetupWizardPoint
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

/* Room position (mm) of each LED of the strip, LED 0 first. */
std::vector<SetupWizardPoint> SetupWizardStripLeds(const SetupWizardStrip& strip, int led_count);

struct SetupWizardState
{
    bool        new_room = false;      /* the room is made at Finish: no Start page */
    bool        devices_only = false;  /* "Add with wizard": just the Devices page */
    float       grid_scale_mm = 10.0f; /* mm per 3D unit, for the 3D view */
    std::vector<std::string> saved_rooms;  /* rooms the Start page can copy from */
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

/* What the Start page copies from a saved room; the rest starts fresh. */
enum SetupWizardCopy
{
    SETUP_COPY_ROOM    = 1,
    SETUP_COPY_SEAT    = 2,
    SETUP_COPY_SCREENS = 4,
    SETUP_COPY_DEVICES = 8,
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

    /* start_from(room, parts): the start values, fresh ("" room) or with parts copied from a saved room. */
    void SetStartFrom(std::function<SetupWizardState(const std::string&, int)> start_from)
    {
        start_from_ = std::move(start_from);
    }

    /* The one button whose light is showing is checked; pressing another hands it over. */
    void Light(class QPushButton* owner, bool on, int ctrl, int zone, int led);
    float RoomWidth() const;
    float RoomDepth() const;
    float RoomHeight() const;
    const std::vector<SetupWizardZone>& Zones() const { return state_.zones; }
    void UpdateSketch();

protected:
    void done(int result) override;
    void showEvent(class QShowEvent* event) override;
    void hideEvent(class QHideEvent* event) override;

private:
    enum Page { PAGE_START = 0, PAGE_ROOM, PAGE_SEAT, PAGE_SCREENS, PAGE_DEVICES, PAGE_STRIPS, PAGE_FINISH };
    void GoTo(int page);
    QWidget* BuildStartPage();
    void     ApplyStart();          /* refills the pages from the Start page's choice */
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

    QListWidget*    steps_ = nullptr;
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
        class QCheckBox* face_seat = nullptr;
        float            keep_yaw = 0.0f;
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
    int reached_ = 0;               /* furthest step so far: the 3D view shows up to here */
    std::function<SetupWizardState(const std::string&, int)> start_from_;
    class QRadioButton* start_fresh_ = nullptr;
    QComboBox*          start_room_ = nullptr;
    std::vector<std::pair<class QCheckBox*, int>> start_parts_;
    std::string         applied_start_;   /* the choice the pages were last filled from */
    QLabel* summary_ = nullptr;
};

#endif
