// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SETUPWIZARDDIALOG_H
#define SETUPWIZARDDIALOG_H

#include "LEDPosition3D.h"
#include <QDialog>
#include <QElapsedTimer>
#include <QPointer>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class DisplayPlane3D;
class LEDViewport3D;
class PluginCard;
class PluginCardSection;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTimer;
class QVBoxLayout;
class RGBControllerInterface;
class SetupWizardHowTo;
class SetupWizardPickRow;
class SetupWizardStepBar;
class StripEditor;
class VirtualReferencePoint3D;
class WallDistanceRow;
struct ControllerTransform;

/* Setup wizard: room, where you sit, screens, devices, strips.
   Everything is in millimetres in the room frame (origin front-left floor corner, +X right,
   +Y up, +Z towards the back wall; the front wall is the one you face at your screen).
   Nothing changes until Finish; the caller applies the result. */

struct SetupWizardScreen
{
    bool        use = false; /* the user adds each one; true when the room already has it */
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

/* An OpenRGB device or custom controller placed by the wizard, or one part of a device. */
struct SetupWizardDevice
{
    /* Own layout: the LEDs where the device already has them, or where OpenRGB's zones put
       them (matrix maps, lines); only moved and turned. Point and Grid re-space the LEDs. */
    enum Shape { OWN_LAYOUT = 0, POINT = 1, GRID = 2 };
    /* Every facing is fixed to the room: moving a device never turns it. KEEP_TURN (offered for
       placed devices) leaves the device turned as it is. */
    enum Facing { FACE_BACK_WALL = 0, FACE_FRONT_WALL, FACE_LEFT_WALL, FACE_RIGHT_WALL,
                  FLAT_UP, FLAT_DOWN, KEEP_TURN };

    /* What is placed: the whole device, one zone or one LED (the scene's granularity numbers).
       A device can be placed in several parts (a speaker pair: left zone, right zone), one
       entry per part, all with the same controller. */
    enum Part { WHOLE = 0, ZONE = 1, ONE_LED = 2 };

    bool        use = false;
    bool        placed = false;     /* already in the scene: moved, not added again */
    int         part = WHOLE;
    int         item = 0;           /* zone index for ZONE, device LED index for ONE_LED */
    int         custom_idx = -1;    /* index in the custom controller list; -1 for an OpenRGB device */
    RGBControllerInterface* controller = nullptr; /* the device, or a custom controller's first one */
    std::string name;
    std::string in_custom;          /* custom controller holding all this device's LEDs: not placed alone */
    std::string held_by;            /* custom controller(s) holding some of its LEDs */
    std::vector<int> held_leds;     /* those LEDs (device LED index): no part can take them */
    int         led_count = 0;
    int         matrix_cols = 0;    /* largest matrix zone; 0 = no matrix, no grid shape */
    int         matrix_rows = 0;
    int         shape = OWN_LAYOUT;
    int         facing = FACE_BACK_WALL;
    std::vector<LEDPosition3D> layout; /* own layout in grid units, around the device's middle */
    std::vector<LEDPosition3D> whole_layout; /* the whole device's own layout, for parts added later */
    float       width_mm = 0.0f;    /* grid: first column to last */
    float       height_mm = 0.0f;   /* grid: first row to last */
    float       x_mm = 0.0f;        /* centre */
    float       y_mm = 0.0f;
    float       z_mm = 0.0f;
    float       rot_x = 0.0f;       /* worked out from facing by Result(); kept for KEEP_TURN */
    float       rot_y = 0.0f;
    float       rot_z = 0.0f;
};

/* The LEDs of all_leds (a whole-device layout) that belong to the device's part. */
std::vector<LEDPosition3D> SetupWizardPartLeds(RGBControllerInterface* controller, const std::vector<LEDPosition3D>& all_leds,
                                               int part, int item);
/* LED spacing (mm) a device is laid out with: a grid spreads over its measured size, a point
   puts every LED in one spot, its own layout keeps 10 mm cells. Preview and Finish share it. */
void SetupWizardDeviceSpacing(const SetupWizardDevice& device, float* sx, float* sy, float* sz);

/* An OpenRGB zone the wizard can lay out as a strip. */
struct SetupWizardZone
{
    RGBControllerInterface* controller = nullptr;
    int         zone_idx = -1;
    std::string name;
    int         led_count = 0;
    bool        likely = true; /* looks like a strip or light bar; the rest show only when asked */
};

/* One corner of a strip: a point in the room (mm). */
struct SetupWizardStripCorner
{
    float x_mm = 0.0f;
    float y_mm = 0.0f;
    float z_mm = 0.0f;
    int   led = -1;  /* LED at this corner; -1 = worked out from the lengths */
};

/* A strip drawn as a path through the room: the start (first LED), each bend, the end (last
   LED). Corners can be anywhere, so one strip can run along the floor, up a wall and across
   the ceiling. LEDs are spread evenly between corners; the wizard never asks for LED density. */
struct SetupWizardStrip
{
    int         zone = -1;       /* index into SetupWizardState::zones */
    int         custom_idx = -1; /* custom controller it was made as (reopened): updated, not added */
    std::string name;
    std::vector<SetupWizardStripCorner> corners;
};

/* Straight-line distance between two corners (mm). */
float SetupWizardStripSpan(const SetupWizardStripCorner& a, const SetupWizardStripCorner& b);
/* The LED at each corner: first 0, last led_count - 1, the rest as set or spread by length. */
std::vector<int> SetupWizardStripCornerLeds(const SetupWizardStrip& strip, int led_count);
/* A slow rainbow along count LEDs that drifts from the first towards the last; it never blinks. */
RGBColor SetupWizardRainbow(int pos, int count, float seconds);
/* Room position (mm) of each LED of the strip, LED 0 first. */
std::vector<Vector3D> SetupWizardStripLeds(const SetupWizardStrip& strip, int led_count);

/* A new room's size until it is measured. */
constexpr float kRoomDefaultWidthMm = 3000.0f;
constexpr float kRoomDefaultDepthMm = 3000.0f;
constexpr float kRoomDefaultHeightMm = 2500.0f;

/* Plugin settings (Setup tab, Wizard settings). */
constexpr const char* kSetupWizardHowToKey = "setup_wizard_howto"; /* bool, default true */
constexpr const char* kSetupWizardUnitsKey = "setup_wizard_units"; /* SetupWizardUnit, default mm */

/* Units the wizard shows lengths in; everything is still kept in mm. */
enum SetupWizardUnit { SETUP_WIZARD_MM = 0, SETUP_WIZARD_CM, SETUP_WIZARD_INCHES };
/* A length as text in the wizard's units: "1200 mm", "120.0 cm", "47.24 in". */
QString SetupWizardLengthText(float mm);

struct SetupWizardState
{
    bool        show_howto = true;     /* a how-to page before each step (Setup tab, Wizard settings) */
    int         units = SETUP_WIZARD_MM;
    bool        new_room = false;      /* the room is only made when Finish is pressed */
    bool        devices_only = false;  /* "Add with wizard": just the Devices page */
    std::string room_name;
    float width_mm = kRoomDefaultWidthMm;   /* left wall to right wall */
    float depth_mm = kRoomDefaultDepthMm;   /* front wall to back wall */
    float height_mm = kRoomDefaultHeightMm;  /* floor to ceiling */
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
    /* fill_capture(combo, chosen source): fills a screen-capture combo (host's list). */
    SetupWizardDialog(const SetupWizardState& start,
                      std::function<void(QComboBox*, const std::string&)> fill_capture,
                      std::function<std::string(const QComboBox*)> capture_id_of,
                      std::function<std::string(const QComboBox*)> capture_label_of,
                      QWidget* parent = nullptr);
    ~SetupWizardDialog() override;

    SetupWizardState Result() const;
    /* "Don't show these again" was ticked on a how-to page. */
    bool HowToHidden() const;
    /* The units picked in the wizard (SetupWizardUnit), to remember for next time. */
    int Units() const;
    /* OpenRGB looked for devices again: carry on with the same ones, wherever they are now. */
    void DevicesChanged(const std::vector<RGBControllerInterface*>& controllers);
    /* The device as OpenRGB has it now, for one the wizard opened with; null while it is not
       connected or OpenRGB is looking for devices. */
    RGBControllerInterface* Live(RGBControllerInterface* opened_with) const;

    /* Set both before showing it.
       light(device, zone, led): zone -1 = whole device as a rainbow that drifts slowly from the
       first LED towards the last; led -1 = that zone as one; else that one LED white on the
       dimmed zone. Every other LED dark. No device puts everything back. */
    void SetLight(std::function<void(RGBControllerInterface*, int, int)> light) { light_ = std::move(light); }
    /* paint(colour): one frame on every LED of every device; the light function puts everything
       back afterwards. */
    using Colour = std::function<RGBColor(RGBControllerInterface*, unsigned int)>;
    void SetPaint(std::function<void(const Colour&)> paint) { paint_ = std::move(paint); }

    /* The one button whose light is showing is checked; pressing another hands it over. */
    void Light(QPushButton* owner, bool on, RGBControllerInterface* controller, int zone, int led);
    float RoomWidth() const;
    float RoomDepth() const;
    float RoomHeight() const;
    const std::vector<SetupWizardZone>& Zones() const { return state_.zones; }
    /* A wall-distance row; axis 0 = side to side, 1 = height, 2 = front to back. Its slider spans the room. */
    WallDistanceRow* MakeWallRow(int axis, QWidget* parent);
    /* "My strip isn't listed": every line-shaped zone. */
    bool ShowAllZones() const { return show_all_zones_; }
    /* Redraw the 3D preview and the strip views; changes within one frame share one rebuild. */
    void UpdateSketch();

protected:
    void done(int result) override;
    void showEvent(class QShowEvent* event) override;
    void hideEvent(class QHideEvent* event) override;

private:
    enum Page { PAGE_ROOM = 0, PAGE_SEAT, PAGE_SCREENS, PAGE_DEVICES, PAGE_STRIPS, PAGE_TEST, PAGE_FINISH };
    struct KnownDevice
    {
        RGBControllerInterface* live = nullptr;
        std::string name;
        std::string location;
    };
    /* By the pointer each had when the wizard opened: state_ keeps those, only Live() is used. */
    std::map<RGBControllerInterface*, KnownDevice> known_;
    void Remember(RGBControllerInterface* controller);

    void GoTo(int page, bool forward = true);
    bool HasHowTo(int page) const;
    QComboBox* units_ = nullptr;
    void SetUnits(int units);
    void UpdateScreenSizes();
    QWidget* BuildRoomPage();
    QWidget* BuildSeatPage();
    QWidget* BuildScreensPage();
    QWidget* BuildDevicesPage();
    QWidget* BuildStripsPage();
    void     AddStripEditor(const SetupWizardStrip& strip);
    QWidget* BuildFinishPage();

    /* Test step: a soft band sweeps the room over the preview's LEDs, on the real devices. */
    QWidget* BuildTestPage();
    void RefreshTestPage();
    void StartSweep(int axis);   /* 0 left to right, 1 front to back, 2 floor to ceiling; -1 stops */
    void ShowOnly(int item);     /* one preview item as a rainbow; -1 stops */
    void SetTestShowing(int axis, int item);
    void UpdateSweepStatus(int axis);
    void PaintSweepFrame();
    void StopTest();
    void FixItem(int item);      /* back to that device's or strip's page */
    struct ViewSource
    {
        int     device = -1;     /* index in device_ui_ */
        int     strip = -1;      /* index in strip_editors_ */
        QString name;
    };
    std::vector<ViewSource> view_sources_; /* one per view_items_ entry */
    std::function<void(const Colour&)> paint_;
    QTimer*        sweep_timer_ = nullptr;
    QElapsedTimer        sweep_clock_;
    int                  sweep_axis_ = -1;
    std::vector<QPushButton*> sweep_buttons_;
    std::vector<QPushButton*> show_buttons_;
    using LedKey = std::pair<RGBControllerInterface*, unsigned int>; /* device, device LED index */
    std::map<LedKey, Vector3D> sweep_where_;        /* 0..1 across the room on each axis */
    std::vector<std::vector<std::pair<size_t, LedKey>>> item_leds_; /* each preview item: LED slot, device LED */
    void ShowColours(const Colour& colour);
    int  return_to_ = -1;   /* Fix it (Test) or Edit (Finish) was pressed: Next goes back to that page */
    QString ReturnText() const;
    /* A slow rainbow drifting along these LEDs, first to last (Show it; Identify on a custom
       controller, whose LEDs span several devices). */
    std::map<LedKey, int> wave_index_;
    bool                  wave_in_view_ = false;   /* also on the 3D view (Test step) */
    void StartWave(const std::vector<LedKey>& keys, bool in_view);
    void StopWave();
    QWidget*             test_rows_ = nullptr;
    QLabel*              test_empty_ = nullptr;
    void RefreshSummary();

    SetupWizardState state_;
    std::function<void(QComboBox*, const std::string&)> fill_capture_;
    std::function<std::string(const QComboBox*)> capture_id_of_;
    std::function<std::string(const QComboBox*)> capture_label_of_;

    SetupWizardStepBar* steps_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    /* The step's page, or its how-to page in front of it the first time the step is reached. */
    QStackedWidget* front_ = nullptr;
    SetupWizardHowTo* howto_ = nullptr;
    bool            howto_showing_ = false;
    int             howto_seen_ = 0; /* one bit per step */
    QPushButton*    back_ = nullptr;
    QPushButton*    next_ = nullptr;
    /* Live 3D view of what is entered so far; owns its own copies, nothing in the scene changes. */
    void FrameRoom();
    LEDViewport3D*  view_ = nullptr;
    std::vector<std::unique_ptr<ControllerTransform>>     view_items_;
    std::vector<std::unique_ptr<VirtualReferencePoint3D>> view_points_;
    std::vector<std::unique_ptr<DisplayPlane3D>>          view_planes_;
    float           framed_size_[3] = {0.0f, 0.0f, 0.0f};
    QTimer*   sketch_timer_ = nullptr;
    void            RebuildSketch();

    QDoubleSpinBox* room_w_ = nullptr;
    QDoubleSpinBox* room_d_ = nullptr;
    QDoubleSpinBox* room_h_ = nullptr;

    WallDistanceRow* seat_side_ = nullptr;
    WallDistanceRow* seat_depth_ = nullptr;
    WallDistanceRow* seat_height_ = nullptr;

    /* Like the devices: a card in the list (+ / -) and settings shown while picked and added. */
    struct ScreenUi
    {
        SetupWizardPickRow* row = nullptr;
        PluginCard* card = nullptr;
        QWidget*         fold = nullptr;
        bool             on = false;
        bool             open = false;
        bool             manual = false;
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
    PluginCard*     screen_list_card_ = nullptr;
    QLabel*               screen_hint_ = nullptr;
    void PickScreen(int screen);
    void UpdateScreenCount();

    struct DeviceUi
    {
        int                card = -1;       /* index in device_cards_ */
        bool               removed = false; /* an added part taken out again */
        QWidget*           box = nullptr;   /* this part's tiles */
        QComboBox*         part = nullptr;
        QComboBox*         item = nullptr;
        QWidget*           which_row = nullptr; /* the zone or LED, Identify, Remove */
        QPushButton* part_identify = nullptr;
        QPushButton* remove = nullptr;
        PluginCardSection* part_tile = nullptr;
        PluginCardSection* shape_tile = nullptr;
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
    /* One per device: a card in the list (+ places it, - takes it out) and its settings, which
       show below the list only while it is picked and placed. Its parts each have a DeviceUi. */
    struct DeviceCardUi
    {
        SetupWizardPickRow* row = nullptr;
        PluginCard*  card = nullptr;   /* the settings */
        bool               on = false;       /* placed in the room */
        bool               open = false;     /* settings showing under the row */
        bool               manual = false;   /* opened by hand: only closed by hand */
        QWidget*           fold = nullptr;   /* holds the settings under the row */
        bool               splittable = false;
        QLabel*            status = nullptr;
        QPushButton* add = nullptr;
        QVBoxLayout* parts = nullptr;
        std::vector<size_t> uis;
    };
    std::vector<DeviceCardUi> device_cards_;
    QVBoxLayout* device_rows_ = nullptr;          /* the list */
    QLabel*            device_hint_ = nullptr;
    PluginCard*  device_list_card_ = nullptr;
    void UpdateDeviceCount();
    int                picked_card_ = -1;
    void PickDevice(int card);
    void CloseAutoOpened(int keep_card, int keep_screen);
    void SetDevicePlaced(int card, bool on);
    void AddDevicePart(size_t index);
    void FillPartItems(size_t index);
    void RefreshDeviceCard(int card);
    bool PartCovers(size_t ui, unsigned int led) const;
    bool Held(size_t ui, unsigned int led) const; /* in a custom controller in the scene */
    std::vector<StripEditor*> strip_editors_;
    bool show_all_zones_ = false;
    QVBoxLayout* strips_layout_ = nullptr;
    std::function<void(RGBControllerInterface*, int, int)> light_;
    QPushButton* light_owner_ = nullptr;
    void TakeLight(QPushButton* owner);
    /* Puts the lights back and pops the button that lit them (only one inside this widget, if given). */
    void LightOff(const QWidget* inside = nullptr);
    int first_page_ = 0;
    void UpdateWallRows();
    std::vector<std::pair<QPointer<QWidget>, int>> wall_rows_;
    int reached_ = 0;               /* furthest step so far: the 3D view shows up to here */
    QLabel* summary_ = nullptr;
    QLabel* finish_title_ = nullptr;
    QVBoxLayout* finish_cards_ = nullptr;
    QLabel* sweep_status_ = nullptr;
};

#endif
