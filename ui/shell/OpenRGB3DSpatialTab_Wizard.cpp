// SPDX-License-Identifier: GPL-2.0-or-later
/* Setup wizard (stage 1a): build the wizard's start state from the current room and apply its result. */

#include "OpenRGB3DSpatialTab.h"
#include "SetupWizardDialog.h"
#include "DisplayPlaneCaptureCombo.h"
#include "GridSpaceUtils.h"
#include "ControllerDisplayUtils.h"
#include "ControllerLayout3D.h"
#include "DeviceLedSender.h"
#include "VirtualController3D.h"
#include "CustomControllerMappingUtils.h"
#include <QColor>
#include <map>
#include <memory>
#include <QGuiApplication>
#include <QMessageBox>
#include <QScreen>
#include <algorithm>
#include <cmath>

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
        const std::vector<RGBControllerInterface*> controllers = api_->GetRGBControllers();
        for(size_t i = 0; i < controllers.size(); i++)
        {
            RGBControllerInterface* c = controllers[i];
            if(!c)
            {
                continue;
            }
            const unsigned int count = c->GetLEDCount();
            if(saved_.find(c) == saved_.end())
            {
                Saved keep;
                keep.mode = c->GetActiveMode();
                for(unsigned int led = 0; led < count; led++)
                {
                    keep.colors.push_back(c->GetColor(led));
                }
                saved_[c] = keep;
                c->SetCustomMode();
            }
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
    struct Saved
    {
        int                   mode = 0;
        std::vector<RGBColor> colors;
    };
    OpenRGBPluginAPIInterface*                    api_;
    std::map<RGBControllerInterface*, Saved>      saved_;
};
}

void OpenRGB3DSpatialTab::OpenSetupWizard()
{
    RunSetupWizard(-1);
}

void OpenRGB3DSpatialTab::OpenSetupWizardForDevice(int ctrl_idx)
{
    RunSetupWizard(ctrl_idx);
}

void OpenRGB3DSpatialTab::RunSetupWizard(int only_ctrl_idx)
{
    const float scale = static_cast<float>(EffectiveGridScaleMm());
    auto to_mm = [scale](float units) { return GridUnitsToMM(units, scale); };

    SetupWizardState start;
    start.room_name = CurrentRoom();
    if(roomWidthSpin())  start.width_mm = static_cast<float>(roomWidthSpin()->value());
    if(roomDepthSpin())  start.depth_mm = static_cast<float>(roomDepthSpin()->value());
    if(roomHeightSpin()) start.height_mm = static_cast<float>(roomHeightSpin()->value());
    start.seat_x_mm = start.width_mm * 0.5f;
    start.seat_z_mm = std::min(900.0f, start.depth_mm * 0.5f);
    for(const std::unique_ptr<VirtualReferencePoint3D>& point : reference_points)
    {
        if(point && point->GetType() == REF_POINT_USER)
        {
            const Vector3D p = point->GetPosition();
            start.seat_x_mm = to_mm(p.x);
            start.seat_y_mm = to_mm(p.y);
            start.seat_z_mm = to_mm(p.z);
            break;
        }
    }

    /* One entry per screen the OS reports; a display plane already on that capture fills it in. */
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
        for(const std::unique_ptr<DisplayPlane3D>& plane : display_planes)
        {
            if(plane && plane->GetCaptureSourceId() == screen.capture_id)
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
    for(int i = 0; i < (int)controllers.size(); i++)
    {
        RGBControllerInterface* controller = controllers[i];
        if(!controller || (start.devices_only && i != only_ctrl_idx))
        {
            continue;
        }
        SetupWizardDevice device;
        device.ctrl_idx = i;
        device.use = start.devices_only;
        device.name = ControllerDisplay::FormatRgbControllerTitle(controller).toStdString();
        device.led_count = (int)controller->GetLEDCount();
        LargestMatrix(controller, &device.matrix_cols, &device.matrix_rows);
        const bool keyboard = controller->GetDeviceType() == DEVICE_TYPE_KEYBOARD;
        const float pitch = keyboard ? kKeyPitchMm : 10.0f;
        device.shape = device.matrix_cols > 0 ? SetupWizardDevice::GRID : SetupWizardDevice::POINT;
        device.facing = keyboard ? SetupWizardDevice::FLAT_UP : SetupWizardDevice::FACE_SEAT;
        device.width_mm = std::max(0, device.matrix_cols - 1) * pitch;
        device.height_mm = std::max(0, device.matrix_rows - 1) * pitch;
        device.x_mm = start.seat_x_mm;
        device.y_mm = std::min(750.0f, start.height_mm);
        device.z_mm = std::max(0.0f, start.seat_z_mm - 400.0f);
        for(const std::unique_ptr<ControllerTransform>& ct : controller_transforms)
        {
            if(ct && ct->controller == controller && !ct->virtual_controller && ct->granularity == 0)
            {
                device.placed = true;
                device.x_mm = to_mm(ct->transform.position.x);
                device.y_mm = to_mm(ct->transform.position.y);
                device.z_mm = to_mm(ct->transform.position.z);
                if(ct->led_spacing_mm_x <= 0.1f)
                {
                    device.shape = SetupWizardDevice::POINT;
                }
                else if(device.matrix_cols > 0)
                {
                    device.width_mm = ct->led_spacing_mm_x * std::max(0, device.matrix_cols - 1);
                    device.height_mm = ct->led_spacing_mm_y * std::max(0, device.matrix_rows - 1);
                }
                break;
            }
        }
        start.devices.push_back(device);

        /* Strips: linear zones the user may lay out with runs. */
        for(unsigned int z = 0; z < controller->GetZoneCount() && !start.devices_only; z++)
        {
            const zone zone_data = controller->GetZone(z);
            const unsigned int leds = controller->GetLEDsInZone(z);
            if(zone_data.type != ZONE_TYPE_LINEAR || leds < 2)
            {
                continue;
            }
            SetupWizardZone strip_zone;
            strip_zone.ctrl_idx = i;
            strip_zone.zone_idx = (int)z;
            strip_zone.led_count = (int)leds;
            strip_zone.name = device.name + " - " + zone_data.name;
            start.zones.push_back(strip_zone);
        }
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
    const bool accepted = wizard.exec() == QDialog::Accepted;
    lights->Restore();
    if(accepted)
    {
        ApplySetupWizard(wizard.Result());
    }
    if(effects_paused)
    {
        startAllEffectsClicked();
    }
}

void OpenRGB3DSpatialTab::ApplySetupWizard(const SetupWizardState& r)
{
    if(roomWidthSpin())  roomWidthSpin()->setValue(r.width_mm);
    if(roomDepthSpin())  roomDepthSpin()->setValue(r.depth_mm);
    if(roomHeightSpin()) roomHeightSpin()->setValue(r.height_mm);

    const float scale = static_cast<float>(EffectiveGridScaleMm());
    auto units = [scale](float x, float y, float z) {
        return Vector3D{MMToGridUnits(x, scale), MMToGridUnits(y, scale), MMToGridUnits(z, scale)};
    };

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

    /* Devices: move the one already in the scene, or add it; LEDs re-spaced for the shape. */
    const std::vector<RGBControllerInterface*> controllers =
        (resource_manager && !DeviceLedSender::IsPaused()) ? resource_manager->GetRGBControllers()
                                                           : std::vector<RGBControllerInterface*>();
    for(const SetupWizardDevice& device : r.devices)
    {
        if(!device.use || device.ctrl_idx < 0 || device.ctrl_idx >= (int)controllers.size())
        {
            continue;
        }
        RGBControllerInterface* controller = controllers[device.ctrl_idx];
        const bool grid = device.shape == SetupWizardDevice::GRID && device.matrix_cols > 0;
        const float sx = grid ? (device.matrix_cols > 1 ? device.width_mm / (device.matrix_cols - 1) : 10.0f)
                              : kPointSpacingMm;
        const float sy = grid ? (device.matrix_rows > 1 ? device.height_mm / (device.matrix_rows - 1) : 10.0f)
                              : kPointSpacingMm;
        const float sz = grid ? 10.0f : kPointSpacingMm;

        int index = -1;
        for(int i = 0; i < (int)controller_transforms.size(); i++)
        {
            const ControllerTransform* ct = controller_transforms[i].get();
            if(ct && ct->controller == controller && !ct->virtual_controller && ct->granularity == 0)
            {
                index = i;
                break;
            }
        }
        if(index < 0)
        {
            const size_t before = controller_transforms.size();
            AddControllerEntryToScene(device.ctrl_idx, 0, 0, sx, sy, sz, false);
            if(controller_transforms.size() == before)
            {
                continue;
            }
            index = (int)controller_transforms.size() - 1;
        }
        ControllerTransform* ct = controller_transforms[index].get();
        ct->led_spacing_mm_x = sx;
        ct->led_spacing_mm_y = sy;
        ct->led_spacing_mm_z = sz;
        ct->led_positions = ControllerLayout3D::GenerateCustomGridLayoutWithSpacing(
            controller, custom_grid_x, custom_grid_y, sx, sy, sz, grid_scale_mm);
        ct->transform.position = units(device.x_mm, device.y_mm, device.z_mm);
        ct->transform.rotation = {device.rot_x, device.rot_y, device.rot_z};
        ControllerLayout3D::MarkWorldPositionsDirty(ct);
        ControllerLayout3D::UpdateWorldPositions(ct);
        SyncControllerLinkedReferencePoint(index);
    }
    for(const SetupWizardStrip& strip : r.strips)
    {
        if(strip.zone >= 0 && strip.zone < (int)r.zones.size())
        {
            AddWizardStrip(strip, r.zones[strip.zone], controllers);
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
}

void OpenRGB3DSpatialTab::MaybeOfferSetupWizard()
{
    if(!resource_manager || !controller_transforms.empty() || !reference_points.empty() || !display_planes.empty())
    {
        return;
    }
    nlohmann::json settings = resource_manager->GetSettings("3DSpatialPlugin");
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
void OpenRGB3DSpatialTab::AddWizardStrip(const SetupWizardStrip& strip, const SetupWizardZone& zone_info,
                                         const std::vector<RGBControllerInterface*>& controllers)
{
    if(zone_info.ctrl_idx < 0 || zone_info.ctrl_idx >= (int)controllers.size() || zone_info.led_count < 1)
    {
        return;
    }
    RGBControllerInterface* controller = controllers[zone_info.ctrl_idx];
    const std::vector<SetupWizardPoint> leds = SetupWizardStripLeds(strip, zone_info.led_count);

    float pitch = 10.0f;
    int first = 0;
    for(size_t k = 0; k < strip.runs.size(); k++)
    {
        const int last = (k + 1 == strip.runs.size()) ? zone_info.led_count - 1 : strip.runs[k].end_led;
        if(last > first && strip.runs[k].length_mm > 0.0f)
        {
            pitch = std::min(pitch, strip.runs[k].length_mm / (float)(last - first));
        }
        first = last;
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

    std::string name = strip.name.empty() ? zone_info.name : strip.name;
    const std::string base = name;
    for(int n = 2;; n++)
    {
        bool taken = false;
        for(const std::unique_ptr<VirtualController3D>& vc : virtual_controllers)
        {
            taken = taken || (vc && vc->GetName() == name);
        }
        if(!taken)
        {
            break;
        }
        name = base + " " + std::to_string(n);
    }

    std::unique_ptr<VirtualController3D> virtual_ctrl =
        std::make_unique<VirtualController3D>(name, w, h, d, mappings, cell, cell, cell);
    virtual_ctrl->SetCategory(VirtualController3D::InferCategoryFromDevice(controller));
    virtual_ctrl->SetBrand(VirtualController3D::InferBrandFromDevice(controller));
    virtual_ctrl->SetModel(VirtualController3D::InferModelFromDevice(controller));
    const int index = (int)virtual_controllers.size();
    virtual_controllers.push_back(std::move(virtual_ctrl));
    virtual_controller_json_files.push_back(std::string());
    SaveCustomController(static_cast<unsigned int>(index));
    UpdateCustomControllersList();

    const size_t before = controller_transforms.size();
    if(!AddCustomControllerToScene(index) || controller_transforms.size() == before)
    {
        return;
    }
    ControllerTransform* ct = controller_transforms.back().get();
    const float scale = static_cast<float>(EffectiveGridScaleMm());
    ct->transform.position = {MMToGridUnits((lo.x + hi.x) * 0.5f, scale), MMToGridUnits((lo.y + hi.y) * 0.5f, scale),
                              MMToGridUnits((lo.z + hi.z) * 0.5f, scale)};
    ct->transform.rotation = {layout == LAYER_Y ? 90.0f : 0.0f, layout == LAYER_X ? 90.0f : 0.0f, 0.0f};
    ControllerLayout3D::MarkWorldPositionsDirty(ct);
    ControllerLayout3D::UpdateWorldPositions(ct);
    SyncControllerLinkedReferencePoint((int)controller_transforms.size() - 1);
}
