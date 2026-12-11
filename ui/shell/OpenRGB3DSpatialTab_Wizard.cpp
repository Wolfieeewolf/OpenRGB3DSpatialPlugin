// SPDX-License-Identifier: GPL-2.0-or-later
/* Setup wizard: build its start state from the current room, apply its result, check it, and the
   Wizard settings tab. */

#include "OpenRGB3DSpatialTab.h"
#include "ui_OpenRGB3DSpatialTab.h"
#include "SetupWizardDialog.h"
#include "SpatialTabLedHelpers.h"
#include "DisplayPlaneCaptureCombo.h"
#include "GridSpaceUtils.h"
#include "ControllerDisplayUtils.h"
#include "ControllerLayout3D.h"
#include "DeviceLedSender.h"
#include "PluginUiUtils.h"
#include "VirtualController3D.h"
#include "CustomControllerMappingUtils.h"
#include "DisplayPlane3D.h"
#include "TransformJson.h"
#include "VirtualReferencePoint3D.h"
#include <QColor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <map>
#include <memory>
#include <QGuiApplication>
#include <QMessageBox>
#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QFrame>
#include <QScreen>
#include <QScrollBar>
#include <algorithm>
#include <cmath>
#include <set>

namespace
{
constexpr const char* kWizardOfferedKey = "setup_wizard_offered";
constexpr float kKeyPitchMm = 19.05f;   /* standard keyboard key pitch */
constexpr float kPointSpacingMm = 0.01f; /* "Point": every LED in one spot */

/* The largest matrix zone OpenRGB reports (only zones whose LEDs we may all address). */
void LargestMatrix(RGBControllerInterface* controller, int* cols, int* rows)
{
    *cols = 0;
    *rows = 0;
    for(unsigned int z = 0; z < controller->GetZoneCount(); z++)
    {
        const zone zone_data = controller->GetZone(z);
        if(zone_data.type != ZONE_TYPE_MATRIX || zone_data.matrix_map.map.empty()
           || controller->GetLEDsInZone(z) < zone_data.leds_count)
        {
            continue;
        }
        if((int)(zone_data.matrix_map.width * zone_data.matrix_map.height) > *cols * *rows)
        {
            *cols = (int)zone_data.matrix_map.width;
            *rows = (int)zone_data.matrix_map.height;
        }
    }
}

}

/* Identify for the wizard: lights one device or zone with a steady rainbow from its first LED
   to its last, or one LED white on its dimmed zone (finding strip corners), and turns the rest
   dark; puts every device's colours and mode back afterwards. No blinking (photosensitivity). */
class WizardLights
{
public:
    explicit WizardLights(OpenRGBPluginAPIInterface* api) : api_(api) {}
    ~WizardLights() { Restore(); }

    void Show(int ctrl_idx, int zone_idx, int one_led)
    {
        if(ctrl_idx < 0)
        {
            Restore();
            return;
        }
        if(!api_ || DeviceLedSender::IsPaused())
        {
            return;
        }
        const std::vector<RGBControllerInterface*> controllers = Prepare();
        for(size_t i = 0; i < controllers.size(); i++)
        {
            RGBControllerInterface* c = controllers[i];
            if(!c)
            {
                continue;
            }
            const unsigned int count = c->GetLEDCount();
            unsigned int first = 0;
            unsigned int lit = count;
            if((int)i == ctrl_idx && zone_idx >= 0
               && !DeviceLedSender::ZoneRange(c, (unsigned int)zone_idx, &first, &lit))
            {
                lit = 0;
            }
            for(unsigned int led = 0; led < count; led++)
            {
                RGBColor color = 0;
                if((int)i == ctrl_idx && led >= first && led < first + lit)
                {
                    const unsigned int pos = led - first;
                    if(one_led >= 0)
                    {
                        color = (int)pos == one_led ? ToRGBColor(255, 255, 255) : ToRGBColor(24, 24, 24);
                    }
                    else
                    {
                        const int hue = lit > 1 ? (int)(300.0f * pos / (lit - 1)) : 0;
                        const QColor q = QColor::fromHsv(hue, 255, 255);
                        color = ToRGBColor(q.red(), q.green(), q.blue());
                    }
                }
                c->SetColor(led, color);
            }
            c->UpdateLEDs();
        }
    }

    /* Check sweep: colour(controller, led) for every LED of every device, one frame. */
    template<typename F> void Paint(F colour)
    {
        if(!api_ || DeviceLedSender::IsPaused())
        {
            return;
        }
        for(RGBControllerInterface* c : Prepare())
        {
            if(!c)
            {
                continue;
            }
            const unsigned int count = c->GetLEDCount();
            for(unsigned int led = 0; led < count; led++)
            {
                c->SetColor(led, colour(c, led));
            }
            c->UpdateLEDs();
        }
    }

    void Restore()
    {
        if(saved_.empty() || !api_ || DeviceLedSender::IsPaused())
        {
            saved_.clear();
            return;
        }
        const std::vector<RGBControllerInterface*> live = api_->GetRGBControllers();
        for(const std::pair<RGBControllerInterface* const, Saved>& entry : saved_)
        {
            RGBControllerInterface* c = entry.first;
            if(std::find(live.begin(), live.end(), c) == live.end())
            {
                continue; /* unplugged while the wizard was open */
            }
            const unsigned int count = std::min<unsigned int>(c->GetLEDCount(), (unsigned int)entry.second.colors.size());
            for(unsigned int led = 0; led < count; led++)
            {
                c->SetColor(led, entry.second.colors[led]);
            }
            c->SetActiveMode(entry.second.mode);
            c->UpdateLEDs();
        }
        saved_.clear();
    }

private:
    /* Remembers each device's colours and mode the first time, then takes it into custom mode. */
    std::vector<RGBControllerInterface*> Prepare()
    {
        const std::vector<RGBControllerInterface*> controllers = api_->GetRGBControllers();
        for(RGBControllerInterface* c : controllers)
        {
            if(!c || saved_.find(c) != saved_.end())
            {
                continue;
            }
            Saved keep;
            keep.mode = c->GetActiveMode();
            const unsigned int count = c->GetLEDCount();
            for(unsigned int led = 0; led < count; led++)
            {
                keep.colors.push_back(c->GetColor(led));
            }
            saved_[c] = keep;
            c->SetCustomMode();
        }
        return controllers;
    }

    struct Saved
    {
        int                   mode = 0;
        std::vector<RGBColor> colors;
    };
    OpenRGBPluginAPIInterface*                    api_;
    std::map<RGBControllerInterface*, Saved>      saved_;
};

void OpenRGB3DSpatialTab::OpenSetupWizard()
{
    /* A room that is already set up: the wizard starts from it and updates it, so check first. */
    if(!controller_transforms.empty() || !reference_points.empty() || !display_planes.empty())
    {
        if(QMessageBox::question(this, tr("Run the wizard again?"),
                                 tr("This room is already set up. Run the setup wizard on it again? It starts from "
                                    "what is there now, and nothing changes until you press Finish.")) != QMessageBox::Yes)
        {
            return;
        }
    }
    RunSetupWizard(-1);
}

void OpenRGB3DSpatialTab::OpenSetupWizardForNewRoom(const std::string& name)
{
    RunSetupWizard(-1, name);
}

void OpenRGB3DSpatialTab::OpenSetupWizardForDevice(int ctrl_idx)
{
    RunSetupWizard(ctrl_idx);
}

/* The wizard's start values: the room as it is now (from_scene), or fresh defaults for a new room. */
SetupWizardState OpenRGB3DSpatialTab::SetupWizardStart(int only_ctrl_idx, bool from_scene)
{
    const nlohmann::json layout = from_scene ? BuildLayoutJson() : nlohmann::json::object();
    float scale = static_cast<float>(EffectiveGridScaleMm());
    if(layout.contains("grid") && layout["grid"].contains("scale_mm") && layout["grid"]["scale_mm"].is_number())
    {
        scale = SafeGridScaleMm(layout["grid"]["scale_mm"].get<float>());
    }
    auto to_mm = [scale](float units) { return GridUnitsToMM(units, scale); };
    auto list = [&layout](const char* key) {
        return (layout.contains(key) && layout[key].is_array()) ? layout[key] : nlohmann::json::array();
    };

    SetupWizardState start;
    start.room_name = CurrentRoom();
    start.grid_scale_mm = static_cast<float>(EffectiveGridScaleMm());
    if(layout.contains("room") && layout["room"].is_object())
    {
        const nlohmann::json& room = layout["room"];
        start.width_mm = room.value("width", start.width_mm);
        start.depth_mm = room.value("depth", start.depth_mm);
        start.height_mm = room.value("height", start.height_mm);
    }
    start.seat_x_mm = start.width_mm * 0.5f;
    start.seat_z_mm = std::min(900.0f, start.depth_mm * 0.5f);
    if(from_scene)
    {
        for(const nlohmann::json& point_json : list("reference_points"))
        {
            std::unique_ptr<VirtualReferencePoint3D> point = VirtualReferencePoint3D::FromJson(point_json);
            if(point && point->GetType() == REF_POINT_USER)
            {
                const Vector3D p = point->GetPosition();
                start.seat_x_mm = to_mm(p.x);
                start.seat_y_mm = to_mm(p.y);
                start.seat_z_mm = to_mm(p.z);
                break;
            }
        }
    }

    /* One entry per screen the OS reports; a display plane on that capture fills it in. */
    std::vector<std::unique_ptr<DisplayPlane3D>> planes;
    if(from_scene)
    {
        for(const nlohmann::json& plane_json : list("display_planes"))
        {
            if(std::unique_ptr<DisplayPlane3D> plane = DisplayPlane3D::FromJson(plane_json))
            {
                planes.push_back(std::move(plane));
            }
        }
    }
    const QList<QScreen*> screens = QGuiApplication::screens();
    const float gap_mm = 50.0f;
    for(int i = 0; i < screens.size(); i++)
    {
        QScreen* qs = screens[i];
        SetupWizardScreen screen;
        screen.name = tr("Screen %1").arg(i + 1).toStdString();
        if(!qs->model().isEmpty())
        {
            screen.name += " (" + qs->model().toStdString() + ")";
        }
        screen.capture_id = "screen_" + std::to_string(i);
        if(qs->physicalSize().width() > 50.0)
        {
            screen.width_mm = static_cast<float>(qs->physicalSize().width());
            screen.height_mm = static_cast<float>(qs->physicalSize().height());
        }
        const float offset = (i - (screens.size() - 1) * 0.5f) * (screen.width_mm + gap_mm);
        screen.x_mm = std::clamp(start.seat_x_mm + offset, 0.0f, start.width_mm);
        screen.y_mm = std::min(1000.0f, start.height_mm);
        screen.z_mm = std::min(200.0f, start.depth_mm);
        for(const std::unique_ptr<DisplayPlane3D>& plane : planes)
        {
            if(plane->GetCaptureSourceId() == screen.capture_id)
            {
                const Transform3D& t = plane->GetTransform();
                screen.width_mm = plane->GetWidthMM();
                screen.height_mm = plane->GetHeightMM();
                screen.x_mm = to_mm(t.position.x);
                screen.y_mm = to_mm(t.position.y);
                screen.z_mm = to_mm(t.position.z);
                screen.yaw_deg = t.rotation.y;
                break;
            }
        }
        start.screens.push_back(screen);
    }

    /* Devices: every OpenRGB device, or just the one "Add with wizard" was pressed on. */
    start.devices_only = only_ctrl_idx >= 0;
    const std::vector<RGBControllerInterface*> controllers =
        (resource_manager && !DeviceLedSender::IsPaused()) ? resource_manager->GetRGBControllers()
                                                           : std::vector<RGBControllerInterface*>();
    const nlohmann::json saved_controllers = from_scene ? list("controllers") : nlohmann::json::array();

    /* Custom controllers in the scene own their devices' LEDs: those devices are not placed
       again on their own (that would double the LEDs). */
    auto scene_custom = [this, from_scene](const VirtualController3D* vc) -> ControllerTransform* {
        for(const std::unique_ptr<ControllerTransform>& ct : controller_transforms)
        {
            if(from_scene && ct && vc && ct->virtual_controller == vc)
            {
                return ct.get();
            }
        }
        return nullptr;
    };
    /* The LEDs of a device that custom controllers in the scene hold, and their names. */
    auto custom_holding = [&](RGBControllerInterface* controller, std::vector<int>* held) -> std::string {
        std::set<int> leds;
        std::string names;
        for(const std::unique_ptr<VirtualController3D>& vc : virtual_controllers)
        {
            if(!vc || !scene_custom(vc.get()))
            {
                continue;
            }
            bool holds = false;
            for(const GridLEDMapping& mapping : vc->GetMappings())
            {
                unsigned int global = 0;
                if(mapping.controller == controller
                   && TryGetObjectCreatorGlobalLedIndex(controller, mapping.zone_idx, mapping.led_idx, &global))
                {
                    leds.insert((int)global);
                    holds = true;
                }
            }
            if(holds)
            {
                names += (names.empty() ? "" : ", ") + vc->GetName();
            }
        }
        held->assign(leds.begin(), leds.end());
        return names;
    };
    const float default_y = std::min(750.0f, start.height_mm);
    const float default_z = std::max(0.0f, start.seat_z_mm - 400.0f);

    for(int i = 0; i < (int)controllers.size(); i++)
    {
        RGBControllerInterface* controller = controllers[i];
        if(!controller || (start.devices_only && i != only_ctrl_idx))
        {
            continue;
        }
        SetupWizardDevice device;
        device.ctrl_idx = i;
        device.controller = controller;
        device.use = start.devices_only;
        device.name = ControllerDisplay::FormatRgbControllerTitle(controller).toStdString();
        device.led_count = (int)controller->GetLEDCount();
        LargestMatrix(controller, &device.matrix_cols, &device.matrix_rows);
        const bool keyboard = controller->GetDeviceType() == DEVICE_TYPE_KEYBOARD;
        const bool strip_device = controller->GetDeviceType() == DEVICE_TYPE_LEDSTRIP;
        const float pitch = keyboard ? kKeyPitchMm : 10.0f;
        device.shape = SetupWizardDevice::OWN_LAYOUT;
        device.facing = keyboard ? SetupWizardDevice::FLAT_UP : SetupWizardDevice::FACE_BACK_WALL;
        device.width_mm = std::max(0, device.matrix_cols - 1) * pitch;
        device.height_mm = std::max(0, device.matrix_rows - 1) * pitch;
        device.x_mm = start.seat_x_mm;
        device.y_mm = default_y;
        device.z_mm = default_z;
        device.held_by = custom_holding(controller, &device.held_leds);
        if(!device.held_leds.empty() && device.held_leds.size() >= controller->GetLEDCount())
        {
            /* All of it is in custom controllers: those are placed instead. */
            device.in_custom = device.held_by;
            device.held_leds.clear();
        }
        else if(!device.held_leds.empty())
        {
            /* Some of it is: the rest can be placed a zone or an LED at a time. */
            const std::set<int> held(device.held_leds.begin(), device.held_leds.end());
            device.part = -1;
            for(unsigned int z = 0; z < controller->GetZoneCount() && device.part < 0; z++)
            {
                bool free = controller->GetLEDsInZone(z) > 0;
                for(unsigned int l = 0; l < controller->GetLEDsInZone(z) && free; l++)
                {
                    free = !held.count((int)(controller->GetZoneStartIndex(z) + l));
                }
                if(free && controller->GetZoneCount() > 1)
                {
                    device.part = SetupWizardDevice::ZONE;
                    device.item = (int)z;
                }
            }
            for(int l = 0; l < (int)controller->GetLEDCount() && device.part < 0; l++)
            {
                if(!held.count(l))
                {
                    device.part = SetupWizardDevice::ONE_LED;
                    device.item = l;
                }
            }
            device.part = std::max(device.part, (int)SetupWizardDevice::WHOLE);
        }
        device.layout = ControllerLayout3D::GenerateCustomGridLayoutWithSpacing(
            controller, custom_grid_x, custom_grid_y, 10.0f, 10.0f, 10.0f, scale);
        device.whole_layout = device.layout;
        const SetupWizardDevice base = device;
        std::vector<SetupWizardDevice> parts; /* zones and LEDs placed on their own */
        for(const nlohmann::json& saved : saved_controllers)
        {
            const int granularity = saved.value("granularity", 0);
            if(saved.value("type", std::string()) != "physical" || granularity < 0 || granularity > 2
               || saved.value("location", std::string()) != controller->GetLocation()
               || saved.value("name", std::string()) != controller->GetName())
            {
                continue;
            }
            /* A zone or LED placed on its own is a part of the device's card. */
            SetupWizardDevice* target = &device;
            const int item = saved.value("item_idx", 0);
            if(granularity != 0)
            {
                parts.push_back(base);
                target = &parts.back();
                target->part = granularity;
                target->item = item;
            }
            Transform3D t;
            TransformJson::ReadTransform(saved, t);
            target->placed = true;
            target->facing = SetupWizardDevice::KEEP_TURN;
            target->x_mm = to_mm(t.position.x);
            target->y_mm = to_mm(t.position.y);
            target->z_mm = to_mm(t.position.z);
            target->rot_x = t.rotation.x;
            target->rot_y = t.rotation.y;
            target->rot_z = t.rotation.z;
            const float spacing_x = (saved.contains("led_spacing_mm") && saved["led_spacing_mm"].is_object())
                                        ? saved["led_spacing_mm"].value("x", 10.0f) : 10.0f;
            const float spacing_y = (saved.contains("led_spacing_mm") && saved["led_spacing_mm"].is_object())
                                        ? saved["led_spacing_mm"].value("y", 10.0f) : 10.0f;
            if(target->matrix_cols > 0 && spacing_x > 0.1f)
            {
                target->width_mm = spacing_x * std::max(0, target->matrix_cols - 1);
                target->height_mm = spacing_y * std::max(0, target->matrix_rows - 1);
            }
            for(const std::unique_ptr<ControllerTransform>& ct : controller_transforms)
            {
                if(ct && ct->controller == controller && !ct->virtual_controller && ct->granularity == granularity
                   && (granularity == 0 || ct->item_idx == item))
                {
                    target->layout = ct->led_positions;
                    break;
                }
            }
        }
        if(!device.placed && !parts.empty())
        {
            device = parts.front();
            parts.erase(parts.begin());
        }
        else if(device.placed)
        {
            parts.clear(); /* the whole device is placed: its parts are not shown apart */
        }
        device.use = (device.use || device.placed) && device.in_custom.empty();

        /* LED strip devices are drawn on the Strips page, not placed here. */
        if(!strip_device || start.devices_only || device.placed)
        {
            start.devices.push_back(device);
            for(SetupWizardDevice& part : parts)
            {
                part.use = part.in_custom.empty();
                start.devices.push_back(part);
            }
        }

        /* Strips: linear zones, and every line-shaped zone of an LED strip device. */
        for(unsigned int z = 0; z < controller->GetZoneCount() && !start.devices_only; z++)
        {
            const zone zone_data = controller->GetZone(z);
            const unsigned int leds = controller->GetLEDsInZone(z);
            const bool line = zone_data.type == ZONE_TYPE_LINEAR
                              || (strip_device && zone_data.type != ZONE_TYPE_MATRIX
                                  && zone_data.type != ZONE_TYPE_SINGLE);
            if(!line || leds < 2)
            {
                continue;
            }
            SetupWizardZone strip_zone;
            strip_zone.ctrl_idx = i;
            strip_zone.controller = controller;
            strip_zone.zone_idx = (int)z;
            strip_zone.led_count = (int)leds;
            strip_zone.name = device.name + " - " + zone_data.name;
            start.zones.push_back(strip_zone);
        }
    }

    /* Custom controllers: strips drawn in this room before reopen on the Strips page; the rest
       are moved and turned as a whole, their layout kept. */
    for(int i = 0; i < (int)virtual_controllers.size() && !start.devices_only; i++)
    {
        VirtualController3D* vc = virtual_controllers[i].get();
        if(!vc || vc->GetMappings().empty())
        {
            continue;
        }
        const nlohmann::json& path = vc->GetWizardPath();
        if(path.is_object() && path.value("room", std::string()) == start.room_name
           && path.contains("corners") && path["corners"].is_array() && path["corners"].size() >= 2)
        {
            const GridLEDMapping& first = vc->GetMappings().front();
            int zone = -1;
            for(int z = 0; z < (int)start.zones.size() && zone < 0; z++)
            {
                zone = (start.zones[z].controller == first.controller
                        && start.zones[z].zone_idx == (int)first.zone_idx) ? z : -1;
            }
            if(zone >= 0)
            {
                SetupWizardStrip strip;
                strip.zone = zone;
                strip.custom_idx = i;
                strip.name = vc->GetName();
                for(const nlohmann::json& c : path["corners"])
                {
                    SetupWizardStripCorner corner;
                    corner.x_mm = c.value("x", 0.0f);
                    corner.y_mm = c.value("y", 0.0f);
                    corner.z_mm = c.value("z", 0.0f);
                    corner.led = c.value("led", -1);
                    strip.corners.push_back(corner);
                }
                start.strips.push_back(strip);
                continue;
            }
        }
        SetupWizardDevice device;
        device.custom_idx = i;
        device.controller = vc->GetMappings().front().controller;
        device.name = vc->GetName();
        device.led_count = (int)vc->GetMappings().size();
        device.x_mm = start.seat_x_mm;
        device.y_mm = default_y;
        device.z_mm = default_z;
        if(const ControllerTransform* ct = scene_custom(vc))
        {
            device.use = device.placed = true;
            device.facing = SetupWizardDevice::KEEP_TURN;
            device.layout = ct->led_positions;
            device.x_mm = to_mm(ct->transform.position.x);
            device.y_mm = to_mm(ct->transform.position.y);
            device.z_mm = to_mm(ct->transform.position.z);
            device.rot_x = ct->transform.rotation.x;
            device.rot_y = ct->transform.rotation.y;
            device.rot_z = ct->transform.rotation.z;
        }
        else
        {
            device.layout = vc->GenerateLEDPositions(scale);
        }
        start.devices.push_back(device);
    }

    return start;
}

void OpenRGB3DSpatialTab::RunSetupWizard(int only_ctrl_idx, const std::string& new_room)
{
    /* The room as it is now; a new room starts fresh. */
    SetupWizardState start = SetupWizardStart(only_ctrl_idx, new_room.empty());
    if(!new_room.empty())
    {
        start.room_name = new_room;
        start.new_room = true;
    }
    {
        const nlohmann::json settings = GetPluginSettings();
        start.show_howto = settings.value(kSetupWizardHowToKey, true);
        start.units = settings.value(kSetupWizardUnitsKey, (int)SETUP_WIZARD_MM);
    }
    SetupWizardDialog wizard(
        start,
        [this](QComboBox* combo, const std::string& prefer) { FillDisplayPlaneCaptureCombo(combo, prefer, true); },
        [](const QComboBox* combo) { return CaptureComboSourceId(combo); },
        [](const QComboBox* combo) { return CaptureComboSourceLabel(combo); },
        this);

    /* Identify needs the LEDs to itself: effects pause while it is in use and start again after. */
    std::shared_ptr<WizardLights> lights = std::make_shared<WizardLights>(resource_manager);
    bool effects_paused = false;
    wizard.SetLight([this, lights, &effects_paused](int ctrl_idx, int zone_idx, int led) {
        if(ctrl_idx >= 0 && effect_running && !effects_paused)
        {
            effects_paused = true;
            stopAllEffectsClicked();
        }
        lights->Show(ctrl_idx, zone_idx, led);
    });
    PluginUiCenterOverParent(&wizard);
    bool accepted = wizard.exec() == QDialog::Accepted;
    if(wizard.HowToHidden())
    {
        nlohmann::json settings = GetPluginSettings();
        settings[kSetupWizardHowToKey] = false;
        SetPluginSettings(settings);
        RefreshWizardSettingsTab();
    }
    lights->Restore();
    int measure_again = -1;
    if(accepted && !new_room.empty() && !StartEmptyRoom(new_room))
    {
        QMessageBox::warning(this, tr("New room"),
                             tr("Could not save the room \"%1\".").arg(QString::fromStdString(new_room)));
        accepted = false;
    }
    if(accepted)
    {
        size_t first_strip = 0;
        const std::vector<ControllerTransform*> placed = ApplySetupWizard(wizard.Result(), &first_strip);
        if(!placed.empty())
        {
            if(effect_running && !effects_paused)
            {
                effects_paused = true;
                stopAllEffectsClicked();
            }
            measure_again = RunSetupWizardCheck(placed, first_strip, *lights);
        }
    }
    if(effects_paused)
    {
        startAllEffectsClicked();
    }
    if(measure_again >= 0)
    {
        OpenSetupWizardForDevice(measure_again);
    }
}

namespace
{
/* Turn a placed device or strip a quarter turn about the vertical, keeping its centre. Lying-flat
   ones (Rx +-90, turned last) turn with Rz; everything else with Ry. */
void QuarterTurn(ControllerTransform* ct)
{
    Rotation3D& r = ct->transform.rotation;
    if(std::fabs(std::fabs(r.x) - 90.0f) < 1.0f)
    {
        r.z = std::remainder(r.z - 90.0f, 360.0f);
    }
    else
    {
        r.y = std::remainder(r.y + 90.0f, 360.0f);
    }
    ControllerLayout3D::MarkWorldPositionsDirty(ct);
    ControllerLayout3D::UpdateWorldPositions(ct);
}
}

/* Step 6, Check: a soft band of white moves slowly across the room (no flashing) so anything lit
   out of turn shows up; each placed item has one-click fixes. Returns a device index to measure
   again, or -1. */
int OpenRGB3DSpatialTab::RunSetupWizardCheck(const std::vector<ControllerTransform*>& placed, size_t first_strip,
                                              WizardLights& lights)
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Check the layout"));
    QVBoxLayout* v = new QVBoxLayout(&dialog);
    QLabel* help = new QLabel(tr("Watch the room: a soft band of light moves slowly across it. Every LED should light "
                                 "as the band passes its real spot. If something lights early, late or in the "
                                 "wrong order, fix it below and sweep again."), &dialog);
    help->setWordWrap(true);
    v->addWidget(help);

    QHBoxLayout* sweeps = new QHBoxLayout();
    QPushButton* left_right = new QPushButton(tr("Left to right"), &dialog);
    QPushButton* front_back = new QPushButton(tr("Front to back"), &dialog);
    QPushButton* bottom_top = new QPushButton(tr("Bottom to top"), &dialog);
    for(QPushButton* b : {left_right, front_back, bottom_top})
    {
        sweeps->addWidget(b);
    }
    sweeps->addStretch(1);
    v->addLayout(sweeps);

    int measure_again = -1;
    QGridLayout* items = new QGridLayout();
    const std::vector<RGBControllerInterface*> controllers = resource_manager->GetRGBControllers();
    for(int row = 0; row < (int)placed.size(); row++)
    {
        ControllerTransform* ct = placed[(size_t)row];
        /* Wizard strips can have their LEDs reversed; other custom controllers keep theirs. */
        const bool strip = ct->virtual_controller != nullptr && (size_t)row >= first_strip;
        QString name = ct->virtual_controller ? QString::fromStdString(ct->virtual_controller->GetName())
                                   : ControllerDisplay::FormatRgbControllerTitle(ct->controller);
        if(!ct->virtual_controller && ct->controller && ct->granularity == 1
           && ct->item_idx >= 0 && ct->item_idx < (int)ct->controller->GetZoneCount())
        {
            name += QStringLiteral(" - ") + QString::fromStdString(ct->controller->GetZoneName(ct->item_idx));
        }
        else if(!ct->virtual_controller && ct->controller && ct->granularity == 2)
        {
            name += QStringLiteral(" - ") + tr("LED %1").arg(ct->item_idx + 1);
        }
        items->addWidget(new QLabel(name, &dialog), row, 0);
        QPushButton* turn = new QPushButton(tr("Turn 90°"), &dialog);
        QPushButton* swap = new QPushButton(tr("Swap ends"), &dialog);
        turn->setToolTip(tr("Turn it a quarter turn where it stands"));
        swap->setToolTip(tr("Turn it round, so its ends change places"));
        items->addWidget(turn, row, 1);
        items->addWidget(swap, row, 2);
        connect(turn, &QPushButton::clicked, &dialog, [this, ct]() { QuarterTurn(ct); SetLayoutDirty(); });
        connect(swap, &QPushButton::clicked, &dialog, [this, ct]() { QuarterTurn(ct); QuarterTurn(ct); SetLayoutDirty(); });
        if(strip)
        {
            QPushButton* reverse = new QPushButton(tr("Reverse LEDs"), &dialog);
            reverse->setToolTip(tr("The LEDs run the other way along the strip (first LED at the other end)"));
            items->addWidget(reverse, row, 3);
            connect(reverse, &QPushButton::clicked, &dialog, [this, ct]() {
                VirtualController3D* vc = ct->virtual_controller;
                std::vector<GridLEDMapping> mappings = vc->GetMappings();
                std::map<unsigned int, std::pair<unsigned int, unsigned int>> range; /* zone -> lowest, highest LED */
                for(const GridLEDMapping& m : mappings)
                {
                    auto it = range.find(m.zone_idx);
                    if(it == range.end())
                    {
                        range[m.zone_idx] = {m.led_idx, m.led_idx};
                    }
                    else
                    {
                        it->second.first = std::min(it->second.first, m.led_idx);
                        it->second.second = std::max(it->second.second, m.led_idx);
                    }
                }
                for(GridLEDMapping& m : mappings)
                {
                    const std::pair<unsigned int, unsigned int>& r = range[m.zone_idx];
                    m.led_idx = r.first + r.second - m.led_idx;
                    CustomControllerMapping::FinalizeMapping(m);
                }
                vc->SetMappings(mappings);
                /* The drawing now starts at the other end. */
                nlohmann::json path = vc->GetWizardPath();
                if(path.is_object() && path.contains("corners") && path["corners"].is_array())
                {
                    const int last_led = (int)mappings.size() - 1;
                    nlohmann::json reversed = nlohmann::json::array();
                    for(auto it = path["corners"].rbegin(); it != path["corners"].rend(); ++it)
                    {
                        nlohmann::json corner = *it;
                        const int led = corner.value("led", -1);
                        corner["led"] = led >= 0 ? last_led - led : -1;
                        reversed.push_back(corner);
                    }
                    path["corners"] = reversed;
                    vc->SetWizardPath(path);
                }
                ct->led_positions = vc->GenerateLEDPositions(grid_scale_mm);
                ControllerLayout3D::MarkWorldPositionsDirty(ct);
                ControllerLayout3D::UpdateWorldPositions(ct);
                for(size_t i = 0; i < virtual_controllers.size(); i++)
                {
                    if(virtual_controllers[i].get() == vc)
                    {
                        SaveCustomController((unsigned int)i);
                    }
                }
                SetLayoutDirty();
            });
        }
        else if(!ct->virtual_controller)
        {
            const auto found = std::find(controllers.begin(), controllers.end(), ct->controller);
            if(found != controllers.end())
            {
                const int ctrl_idx = (int)(found - controllers.begin());
                QPushButton* again = new QPushButton(tr("Measure again"), &dialog);
                items->addWidget(again, row, 3);
                connect(again, &QPushButton::clicked, &dialog, [&dialog, &measure_again, ctrl_idx]() {
                    measure_again = ctrl_idx;
                    dialog.accept();
                });
            }
        }
    }
    /* Many devices: the list scrolls rather than pushing Close off the screen. */
    QWidget* items_box = new QWidget(&dialog);
    items_box->setLayout(items);
    QScrollArea* items_scroll = new QScrollArea(&dialog);
    items_scroll->setWidgetResizable(true);
    items_scroll->setFrameShape(QFrame::NoFrame);
    items_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    items_scroll->setWidget(items_box);
    items_scroll->setMinimumWidth(items_box->sizeHint().width() + items_scroll->verticalScrollBar()->sizeHint().width());
    items_scroll->setMaximumHeight(items_box->sizeHint().height() + 4);
    v->addWidget(items_scroll, 1);
    QLabel* more = new QLabel(tr("Anything else can be fixed in the 3D view or the Custom Controller creator."), &dialog);
    more->setWordWrap(true);
    v->addWidget(more);
    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    v->addWidget(buttons);

    /* LED -> where it is along the sweep (0 at the start wall, 1 at the far one). */
    const float scale = static_cast<float>(EffectiveGridScaleMm());
    const float room[3] = {MMToGridUnits(roomWidthSpin() ? (float)roomWidthSpin()->value() : 3000.0f, scale),
                           MMToGridUnits(roomDepthSpin() ? (float)roomDepthSpin()->value() : 3000.0f, scale),
                           MMToGridUnits(roomHeightSpin() ? (float)roomHeightSpin()->value() : 2500.0f, scale)};
    int axis = -1;
    QElapsedTimer clock;
    QTimer timer;
    timer.setInterval(50);
    std::map<std::pair<RGBControllerInterface*, unsigned int>, Vector3D> where;
    auto collect = [this, &where]() {
        where.clear();
        for(const std::unique_ptr<ControllerTransform>& t : controller_transforms)
        {
            if(!t)
            {
                continue;
            }
            ControllerLayout3D::EnsureWorldPositions(t.get());
            for(const LEDPosition3D& led : t->led_positions)
            {
                unsigned int global = 0;
                if(led.controller && DeviceLedSender::GlobalLedIndex(led.controller, led.zone_idx, led.led_idx, &global))
                {
                    where[{led.controller, global}] = led.world_position;
                }
            }
        }
    };
    connect(&timer, &QTimer::timeout, &dialog, [&]() {
        const float seconds = 6.0f;
        const float t = clock.elapsed() / 1000.0f / seconds * 1.3f - 0.15f; /* starts and ends off the walls */
        if(t > 1.15f)
        {
            timer.stop();
        }
        const float band = 0.08f;
        lights.Paint([&](RGBControllerInterface* c, unsigned int led) -> RGBColor {
            auto it = where.find({c, led});
            if(it == where.end() || axis < 0)
            {
                return 0;
            }
            const float pos = axis == 0 ? it->second.x : axis == 1 ? it->second.z : it->second.y;
            const float along = pos / std::max(1.0f, room[axis]);
            const float level = std::max(0.0f, 1.0f - std::fabs(along - t) / band);
            const int value = (int)(255.0f * level);
            return ToRGBColor(value, value, value);
        });
    });
    auto start_sweep = [&](int which) {
        axis = which;
        collect();
        clock.restart();
        timer.start();
    };
    connect(left_right, &QPushButton::clicked, &dialog, [&]() { start_sweep(0); });
    connect(front_back, &QPushButton::clicked, &dialog, [&]() { start_sweep(1); });
    connect(bottom_top, &QPushButton::clicked, &dialog, [&]() { start_sweep(2); });

    dialog.adjustSize();
    if(QScreen* screen = this->screen())
    {
        dialog.resize(dialog.size().boundedTo(screen->availableGeometry().size() - QSize(40, 60)));
    }
    PluginUiCenterOverParent(&dialog);
    dialog.exec();
    timer.stop();
    lights.Restore();
    return measure_again;
}

std::vector<ControllerTransform*> OpenRGB3DSpatialTab::ApplySetupWizard(const SetupWizardState& r, size_t* first_strip)
{
    std::vector<ControllerTransform*> placed;
    const float scale = static_cast<float>(EffectiveGridScaleMm());
    auto units = [scale](float x, float y, float z) {
        return Vector3D{MMToGridUnits(x, scale), MMToGridUnits(y, scale), MMToGridUnits(z, scale)};
    };

    /* "Add with wizard" only places its device: room, seat and screens stay as they are. */
    if(!r.devices_only)
    {
        if(roomWidthSpin())  roomWidthSpin()->setValue(r.width_mm);
        if(roomDepthSpin())  roomDepthSpin()->setValue(r.depth_mm);
        if(roomHeightSpin()) roomHeightSpin()->setValue(r.height_mm);

        /* Your seat: move the first user point, or add one. */
        VirtualReferencePoint3D* seat = nullptr;
        for(const std::unique_ptr<VirtualReferencePoint3D>& point : reference_points)
        {
            if(point && point->GetType() == REF_POINT_USER)
            {
                seat = point.get();
                break;
            }
        }
        const Vector3D seat_pos = units(r.seat_x_mm, r.seat_y_mm, r.seat_z_mm);
        if(seat)
        {
            seat->SetPosition(seat_pos);
        }
        else
        {
            std::unique_ptr<VirtualReferencePoint3D> point = std::make_unique<VirtualReferencePoint3D>(
                tr("Your head").toStdString(), REF_POINT_USER, seat_pos.x, seat_pos.y, seat_pos.z);
            point->SetDisplayColor(VirtualReferencePoint3D::GetDefaultColor(REF_POINT_USER));
            point->SetVisible(false);
            reference_points.push_back(std::move(point));
            seat = reference_points.back().get();
        }
        if(!seat->IsVisible())
        {
            for(int i = 0; i < (int)reference_points.size(); i++)
            {
                if(reference_points[i].get() == seat)
                {
                    AddControllerEntryToScene(-2, 0, i, 0.0f, 0.0f, 0.0f, false);
                    break;
                }
            }
        }

        /* Screens: update the plane already on that capture, or add one with its monitor point. */
        for(const SetupWizardScreen& screen : r.screens)
        {
            if(!screen.use)
            {
                continue;
            }
            DisplayPlane3D* plane = nullptr;
            for(const std::unique_ptr<DisplayPlane3D>& existing : display_planes)
            {
                if(existing && !screen.capture_id.empty() && existing->GetCaptureSourceId() == screen.capture_id)
                {
                    plane = existing.get();
                    break;
                }
            }
            if(!plane)
            {
                display_planes.push_back(std::make_unique<DisplayPlane3D>(screen.name));
                plane = display_planes.back().get();
                plane->SetVisible(false);
            }
            plane->SetWidthMM(screen.width_mm);
            plane->SetHeightMM(screen.height_mm);
            plane->SetCaptureSourceId(screen.capture_id);
            plane->SetCaptureLabel(screen.capture_label);
            Transform3D& t = plane->GetTransform();
            t.position = units(screen.x_mm, screen.y_mm, screen.z_mm);
            t.rotation.y = screen.yaw_deg;

            const int ref_index = plane->GetReferencePointIndex();
            VirtualReferencePoint3D* ref = (ref_index >= 0 && ref_index < (int)reference_points.size())
                                               ? reference_points[ref_index].get() : nullptr;
            if(!ref)
            {
                std::unique_ptr<VirtualReferencePoint3D> point = std::make_unique<VirtualReferencePoint3D>(
                    plane->GetName() + " Reference", REF_POINT_MONITOR, t.position.x, t.position.y, t.position.z);
                point->SetDisplayColor(0x00FF00);
                point->SetVisible(false);
                plane->SetReferencePointIndex((int)reference_points.size());
                reference_points.push_back(std::move(point));
                ref = reference_points.back().get();
            }
            ref->SetPosition(t.position);
            ref->SetRotation(t.rotation);
            if(!plane->IsVisible())
            {
                AddControllerEntryToScene(-3, 0, plane->GetId(), 0.0f, 0.0f, 0.0f, false);
            }
        }
    }

    /* Devices: move the one already in the scene, or add it. */
    const std::vector<RGBControllerInterface*> controllers =
        (resource_manager && !DeviceLedSender::IsPaused()) ? resource_manager->GetRGBControllers()
                                                           : std::vector<RGBControllerInterface*>();
    for(const SetupWizardDevice& device : r.devices)
    {
        if(!device.use)
        {
            continue;
        }
        int index = -1;
        if(device.custom_idx >= 0)
        {
            /* A custom controller keeps its layout: only moved and turned. */
            if(device.custom_idx >= (int)virtual_controllers.size())
            {
                continue;
            }
            const VirtualController3D* vc = virtual_controllers[device.custom_idx].get();
            for(int i = 0; i < (int)controller_transforms.size() && index < 0; i++)
            {
                index = (controller_transforms[i] && controller_transforms[i]->virtual_controller == vc) ? i : -1;
            }
            if(index < 0)
            {
                const size_t before = controller_transforms.size();
                if(!AddCustomControllerToScene(device.custom_idx) || controller_transforms.size() == before)
                {
                    continue;
                }
                index = (int)controller_transforms.size() - 1;
            }
        }
        else
        {
            if(device.ctrl_idx < 0 || device.ctrl_idx >= (int)controllers.size() || !device.in_custom.empty())
            {
                continue;
            }
            RGBControllerInterface* controller = controllers[device.ctrl_idx];
            const bool own = device.shape == SetupWizardDevice::OWN_LAYOUT;
            const bool grid = device.shape == SetupWizardDevice::GRID && device.matrix_cols > 0;
            const float sx = own ? 10.0f : grid ? (device.matrix_cols > 1 ? device.width_mm / (device.matrix_cols - 1) : 10.0f)
                                                : kPointSpacingMm;
            const float sy = own ? 10.0f : grid ? (device.matrix_rows > 1 ? device.height_mm / (device.matrix_rows - 1) : 10.0f)
                                                : kPointSpacingMm;
            const float sz = (own || grid) ? 10.0f : kPointSpacingMm;
            /* The whole device, or the zone or LED this part places. */
            const int item = device.part == SetupWizardDevice::WHOLE ? 0 : device.item;
            for(int i = 0; i < (int)controller_transforms.size() && index < 0; i++)
            {
                const ControllerTransform* ct = controller_transforms[i].get();
                index = (ct && ct->controller == controller && !ct->virtual_controller && ct->granularity == device.part
                         && (device.part == SetupWizardDevice::WHOLE || ct->item_idx == item)) ? i : -1;
            }
            if(index < 0)
            {
                const size_t before = controller_transforms.size();
                AddControllerEntryToScene(device.ctrl_idx, device.part, item, sx, sy, sz, false);
                if(controller_transforms.size() == before)
                {
                    continue;
                }
                index = (int)controller_transforms.size() - 1;
            }
            else if(!own)
            {
                /* Point and Grid re-space the LEDs; Own layout leaves them as they are. */
                ControllerTransform* ct = controller_transforms[index].get();
                ct->led_spacing_mm_x = sx;
                ct->led_spacing_mm_y = sy;
                ct->led_spacing_mm_z = sz;
                ct->led_positions = SetupWizardPartLeds(
                    controller,
                    ControllerLayout3D::GenerateCustomGridLayoutWithSpacing(controller, custom_grid_x, custom_grid_y,
                                                                            sx, sy, sz, grid_scale_mm),
                    device.part, item);
            }
        }
        ControllerTransform* ct = controller_transforms[index].get();
        ct->transform.position = units(device.x_mm, device.y_mm, device.z_mm);
        ct->transform.rotation = {device.rot_x, device.rot_y, device.rot_z};
        ControllerLayout3D::MarkWorldPositionsDirty(ct);
        ControllerLayout3D::UpdateWorldPositions(ct);
        SyncControllerLinkedReferencePoint(index);
        placed.push_back(ct);
    }
    if(first_strip)
    {
        *first_strip = placed.size();
    }
    for(const SetupWizardStrip& strip : r.strips)
    {
        if(strip.zone >= 0 && strip.zone < (int)r.zones.size())
        {
            if(ControllerTransform* ct = AddWizardStrip(strip, r.zones[strip.zone], controllers))
            {
                placed.push_back(ct);
            }
        }
    }
    if(viewport)
    {
        viewport->SetControllerTransforms(&controller_transforms);
        viewport->update();
    }

    SetLayoutDirty();
    UpdateReferencePointsList();
    UpdateDisplayPlanesList();
    NotifyDisplayPlaneChanged();
    UpdateAvailableControllersList();
    return placed;
}

void OpenRGB3DSpatialTab::MaybeOfferSetupWizard()
{
    if(!resource_manager || !controller_transforms.empty() || !reference_points.empty() || !display_planes.empty())
    {
        return;
    }
    nlohmann::json settings = GetPluginSettings();
    if(settings.value(kWizardOfferedKey, false))
    {
        return;
    }
    settings[kWizardOfferedKey] = true;
    SetPluginSettings(settings);

    if(QMessageBox::question(this, tr("Set up your room"),
                             tr("This room is empty. Run the setup wizard to measure the room, where you sit "
                                "and your screens? You can run it any time from the Wizard button next to the "
                                "room picker.")) == QMessageBox::Yes)
    {
        OpenSetupWizard();
    }
}

/* A strip becomes a custom controller: each LED goes in the cell nearest its measured spot.
   Cells are as big as the closest LED gap allows (at most 10 mm), so LEDs never share one. The
   axis the strip spans least becomes the layer axis (a ceiling strip is one layer, not hundreds),
   and the placed controller is turned so the grid lines up with the room again. */
ControllerTransform* OpenRGB3DSpatialTab::AddWizardStrip(const SetupWizardStrip& strip, const SetupWizardZone& zone_info,
                                         const std::vector<RGBControllerInterface*>& controllers)
{
    if(zone_info.ctrl_idx < 0 || zone_info.ctrl_idx >= (int)controllers.size() || zone_info.led_count < 1)
    {
        return nullptr;
    }
    RGBControllerInterface* controller = controllers[zone_info.ctrl_idx];
    const std::vector<SetupWizardPoint> leds = SetupWizardStripLeds(strip, zone_info.led_count);

    float pitch = 10.0f;
    const std::vector<int> corner_leds = SetupWizardStripCornerLeds(strip, zone_info.led_count);
    for(size_t k = 0; k + 1 < strip.corners.size(); k++)
    {
        const float length = SetupWizardStripSpan(strip.corners[k], strip.corners[k + 1]);
        const int gaps = corner_leds[k + 1] - corner_leds[k];
        if(gaps > 0 && length > 0.0f)
        {
            pitch = std::min(pitch, length / (float)gaps);
        }
    }
    const float cell = std::clamp(std::floor(pitch), 1.0f, 10.0f);

    SetupWizardPoint lo = leds.front();
    SetupWizardPoint hi = leds.front();
    for(const SetupWizardPoint& p : leds)
    {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    const float span_x = hi.x - lo.x;
    const float span_y = hi.y - lo.y;
    const float span_z = hi.z - lo.z;

    /* Grid axes (column, row, layer) from room axes, and the turn that maps them back. */
    enum { LAYER_Z, LAYER_Y, LAYER_X } layout = LAYER_Z;
    if(span_y <= span_z && span_y <= span_x)
    {
        layout = LAYER_Y; /* rows = room depth, layers = height; turned 90 degrees about X */
    }
    else if(span_x < span_z && span_x < span_y)
    {
        layout = LAYER_X; /* columns = room depth (back to front), layers = side; 90 degrees about Y */
    }
    auto cell_of = [cell](float v) { return (int)std::lround(v / cell); };

    std::vector<GridLEDMapping> mappings;
    int w = 1, h = 1, d = 1;
    for(int i = 0; i < (int)leds.size(); i++)
    {
        const SetupWizardPoint& p = leds[(size_t)i];
        GridLEDMapping mapping;
        switch(layout)
        {
        case LAYER_Y:
            mapping.x = cell_of(p.x - lo.x);
            mapping.y = cell_of(p.z - lo.z);
            mapping.z = cell_of(hi.y - p.y);
            break;
        case LAYER_X:
            mapping.x = cell_of(hi.z - p.z);
            mapping.y = cell_of(p.y - lo.y);
            mapping.z = cell_of(p.x - lo.x);
            break;
        default:
            mapping.x = cell_of(p.x - lo.x);
            mapping.y = cell_of(p.y - lo.y);
            mapping.z = cell_of(p.z - lo.z);
            break;
        }
        mapping.controller = controller;
        mapping.zone_idx = (unsigned int)zone_info.zone_idx;
        mapping.led_idx = (unsigned int)i;
        mapping.granularity = 2;
        CustomControllerMapping::FinalizeMapping(mapping);
        w = std::max(w, mapping.x + 1);
        h = std::max(h, mapping.y + 1);
        d = std::max(d, mapping.z + 1);
        mappings.push_back(mapping);
    }

    /* A reopened strip updates the custom controller it was made as; a new one gets its own. */
    const int reopened = (strip.custom_idx >= 0 && strip.custom_idx < (int)virtual_controllers.size()
                          && virtual_controllers[strip.custom_idx]) ? strip.custom_idx : -1;
    std::string name = strip.name.empty() ? zone_info.name : strip.name;
    const std::string base = name;
    for(int n = 2;; n++)
    {
        bool taken = false;
        for(int i = 0; i < (int)virtual_controllers.size(); i++)
        {
            taken = taken || (i != reopened && virtual_controllers[i] && virtual_controllers[i]->GetName() == name);
        }
        if(!taken)
        {
            break;
        }
        name = base + " " + std::to_string(n);
    }

    /* The drawing goes in the controller's file so the wizard can reopen it in this room. */
    nlohmann::json path;
    path["room"] = CurrentRoom();
    path["corners"] = nlohmann::json::array();
    for(const SetupWizardStripCorner& corner : strip.corners)
    {
        path["corners"].push_back({{"x", corner.x_mm}, {"y", corner.y_mm}, {"z", corner.z_mm}, {"led", corner.led}});
    }

    std::unique_ptr<VirtualController3D> virtual_ctrl =
        std::make_unique<VirtualController3D>(name, w, h, d, mappings, cell, cell, cell);
    virtual_ctrl->SetCategory(VirtualController3D::InferCategoryFromDevice(controller));
    virtual_ctrl->SetBrand(VirtualController3D::InferBrandFromDevice(controller));
    virtual_ctrl->SetModel(VirtualController3D::InferModelFromDevice(controller));
    virtual_ctrl->SetWizardPath(path);

    int index = -1;
    int transform_index = -1;
    if(reopened >= 0)
    {
        /* Swap it in place: the scene entries that showed the old one now show the new one. */
        const VirtualController3D* old_ptr = virtual_controllers[reopened].get();
        virtual_controllers[reopened] = std::move(virtual_ctrl);
        VirtualController3D* new_ptr = virtual_controllers[reopened].get();
        for(int i = 0; i < (int)controller_transforms.size(); i++)
        {
            ControllerTransform* t = controller_transforms[i].get();
            if(t && t->virtual_controller == old_ptr)
            {
                t->virtual_controller = new_ptr;
                t->led_spacing_mm_x = new_ptr->GetSpacingX();
                t->led_spacing_mm_y = new_ptr->GetSpacingY();
                t->led_spacing_mm_z = new_ptr->GetSpacingZ();
                t->led_positions = new_ptr->GenerateLEDPositions(grid_scale_mm);
                const int row = TransformIndexToControllerListRow(i);
                if(row >= 0)
                {
                    scene_controllers_.setTextAt(row, QString("[Custom] ") + QString::fromStdString(name));
                }
                transform_index = transform_index < 0 ? i : transform_index;
            }
        }
        index = reopened;
    }
    else
    {
        index = (int)virtual_controllers.size();
        virtual_controllers.push_back(std::move(virtual_ctrl));
        virtual_controller_json_files.push_back(std::string());
    }
    SaveCustomController(static_cast<unsigned int>(index));
    UpdateCustomControllersList();

    if(transform_index < 0)
    {
        const size_t before = controller_transforms.size();
        if(!AddCustomControllerToScene(index) || controller_transforms.size() == before)
        {
            return nullptr;
        }
        transform_index = (int)controller_transforms.size() - 1;
    }
    ControllerTransform* ct = controller_transforms[transform_index].get();
    const float scale = static_cast<float>(EffectiveGridScaleMm());
    ct->transform.position = {MMToGridUnits((lo.x + hi.x) * 0.5f, scale), MMToGridUnits((lo.y + hi.y) * 0.5f, scale),
                              MMToGridUnits((lo.z + hi.z) * 0.5f, scale)};
    ct->transform.rotation = {layout == LAYER_Y ? 90.0f : 0.0f, layout == LAYER_X ? 90.0f : 0.0f, 0.0f};
    ControllerLayout3D::MarkWorldPositionsDirty(ct);
    ControllerLayout3D::UpdateWorldPositions(ct);
    SyncControllerLinkedReferencePoint(transform_index);
    return ct;
}

void OpenRGB3DSpatialTab::BuildWizardSettingsTab()
{
    if(!ui || !ui->settingsTabs || wizard_howto_box_)
    {
        return;
    }
    QScrollArea* scroll = new QScrollArea(ui->settingsTabs);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    QWidget* page = new QWidget(scroll);
    QVBoxLayout* column = new QVBoxLayout(page);

    QGroupBox* howto = new QGroupBox(tr("How-to pages"), page);
    QVBoxLayout* howto_layout = new QVBoxLayout(howto);
    wizard_howto_box_ = new QCheckBox(tr("Show a how-to page before each step"), howto);
    QLabel* howto_help = new QLabel(tr("A short moving drawing of what to measure, with a worked example. "
                                       "The Room page also lists what you'll need."), howto);
    howto_help->setWordWrap(true);
    howto_layout->addWidget(wizard_howto_box_);
    howto_layout->addWidget(howto_help);
    column->addWidget(howto);

    QGroupBox* units = new QGroupBox(tr("Units"), page);
    QVBoxLayout* units_layout = new QVBoxLayout(units);
    wizard_units_combo_ = new QComboBox(units);
    wizard_units_combo_->addItem(tr("Millimetres (mm)"), (int)SETUP_WIZARD_MM);
    wizard_units_combo_->addItem(tr("Centimetres (cm)"), (int)SETUP_WIZARD_CM);
    wizard_units_combo_->addItem(tr("Inches (in)"), (int)SETUP_WIZARD_INCHES);
    QLabel* units_help = new QLabel(tr("What the wizard shows and takes lengths in. The arrows still move "
                                       "1 mm at a time, and the layout is saved in mm either way."), units);
    units_help->setWordWrap(true);
    units_layout->addWidget(wizard_units_combo_);
    units_layout->addWidget(units_help);
    column->addWidget(units);
    column->addStretch(1);

    scroll->setWidget(page);
    ui->settingsTabs->addTab(scroll, tr("Wizard"));
    RefreshWizardSettingsTab();

    connect(wizard_howto_box_, &QCheckBox::toggled, this, [this](bool on) {
        nlohmann::json settings = GetPluginSettings();
        settings[kSetupWizardHowToKey] = on;
        SetPluginSettings(settings);
    });
    connect(wizard_units_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        nlohmann::json settings = GetPluginSettings();
        settings[kSetupWizardUnitsKey] = wizard_units_combo_->currentData().toInt();
        SetPluginSettings(settings);
    });
}

void OpenRGB3DSpatialTab::RefreshWizardSettingsTab()
{
    if(!wizard_howto_box_ || !wizard_units_combo_)
    {
        return;
    }
    const nlohmann::json settings = GetPluginSettings();
    const QSignalBlocker block_howto(wizard_howto_box_);
    const QSignalBlocker block_units(wizard_units_combo_);
    wizard_howto_box_->setChecked(settings.value(kSetupWizardHowToKey, true));
    const int at = wizard_units_combo_->findData(settings.value(kSetupWizardUnitsKey, (int)SETUP_WIZARD_MM));
    wizard_units_combo_->setCurrentIndex(std::max(0, at));
}
