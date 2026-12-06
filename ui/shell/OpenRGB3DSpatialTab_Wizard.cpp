// SPDX-License-Identifier: GPL-2.0-or-later
/* Setup wizard (stage 1a): build the wizard's start state from the current room and apply its result. */

#include "OpenRGB3DSpatialTab.h"
#include "SetupWizardDialog.h"
#include "DisplayPlaneCaptureCombo.h"
#include "GridSpaceUtils.h"
#include "ControllerDisplayUtils.h"
#include "ControllerLayout3D.h"
#include "DeviceLedSender.h"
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

/* Identify for the wizard: lights one device with a steady rainbow from its first LED to its
   last and turns the others dark; puts every device's colours and mode back afterwards.
   No blinking anywhere (photosensitivity). */
class WizardLights
{
public:
    explicit WizardLights(OpenRGBPluginAPIInterface* api) : api_(api) {}
    ~WizardLights() { Restore(); }

    void Show(int ctrl_idx)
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
            for(unsigned int led = 0; led < count; led++)
            {
                RGBColor color = 0;
                if((int)i == ctrl_idx)
                {
                    const int hue = count > 1 ? (int)(300.0f * led / (count - 1)) : 0;
                    const QColor q = QColor::fromHsv(hue, 255, 255);
                    color = ToRGBColor(q.red(), q.green(), q.blue());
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

    bool Used() const { return used_; }
    void MarkUsed() { used_ = true; }

private:
    struct Saved
    {
        int                   mode = 0;
        std::vector<RGBColor> colors;
    };
    OpenRGBPluginAPIInterface*                    api_;
    std::map<RGBControllerInterface*, Saved>      saved_;
    bool                                          used_ = false;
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
    wizard.SetIdentify([this, lights, &effects_paused](int ctrl_idx) {
        if(ctrl_idx >= 0 && effect_running && !effects_paused)
        {
            effects_paused = true;
            stopAllEffectsClicked();
        }
        lights->Show(ctrl_idx);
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
