// SPDX-License-Identifier: GPL-2.0-or-later
/* Setup wizard (stage 1a): build the wizard's start state from the current room and apply its result. */

#include "OpenRGB3DSpatialTab.h"
#include "SetupWizardDialog.h"
#include "DisplayPlaneCaptureCombo.h"
#include "GridSpaceUtils.h"
#include <QGuiApplication>
#include <QMessageBox>
#include <QScreen>
#include <algorithm>
#include <cmath>

namespace
{
constexpr const char* kWizardOfferedKey = "setup_wizard_offered";
}

void OpenRGB3DSpatialTab::OpenSetupWizard()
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

    SetupWizardDialog wizard(
        start,
        [this](QComboBox* combo, const std::string& prefer) { FillDisplayPlaneCaptureCombo(combo, prefer, true); },
        [](const QComboBox* combo) { return CaptureComboSourceId(combo); },
        [](const QComboBox* combo) { return CaptureComboSourceLabel(combo); },
        this);
    if(wizard.exec() == QDialog::Accepted)
    {
        ApplySetupWizard(wizard.Result());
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
        reference_points.push_back(std::move(point));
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
