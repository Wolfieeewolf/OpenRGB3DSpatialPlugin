// SPDX-License-Identifier: GPL-2.0-or-later

#include "OpenRGB3DSpatialTab.h"
#include "DisplayPlaneDialog.h"
#include "DisplayPlaneManager.h"
#include "ScreenCaptureManager.h"
#include "DisplayPlaneCaptureCombo.h"
#include "DisplayPlaneCaptureLabels.h"
#include "GridSpaceUtils.h"
#include "PluginUiUtils.h"
#include "ObjectCreatorTabPanel.h"
#include "SceneObjectEditHostPanel.h"
#include "ui_OpenRGB3DSpatialTab.h"
#include <QPushButton>
#include <QSignalBlocker>
#include <QComboBox>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

static QString DisplayPlaneListLabel(const DisplayPlane3D& plane)
{
    QString label = QString::fromStdString(plane.GetName()) +
                    QString(" (%1 x %2 mm)")
                        .arg(plane.GetWidthMM(), 0, 'f', 0)
                        .arg(plane.GetHeightMM(), 0, 'f', 0);
    const std::string& capture_id = plane.GetCaptureSourceId();
    if(capture_id.empty())
    {
        return label;
    }
    QString capture = QString::fromStdString(plane.GetCaptureLabel());
    if(capture.isEmpty())
    {
        capture = QString::fromStdString(capture_id);
    }
    return label + QStringLiteral(" — ") + capture;
}

/** `name`, or with the first free number after it: Screen Mirror tells displays apart by name. */
std::string OpenRGB3DSpatialTab::FreeDisplayPlaneName(const std::string& name, const DisplayPlane3D* renamed) const
{
    const auto taken = [this, renamed](const std::string& candidate) {
        return std::any_of(display_planes.begin(), display_planes.end(), [&](const std::unique_ptr<DisplayPlane3D>& plane) {
            return plane.get() != renamed && plane->GetName() == candidate;
        });
    };
    std::string free_name = name;
    for(int number = 2; taken(free_name); ++number)
    {
        free_name = name + " " + std::to_string(number);
    }
    return free_name;
}

/** Screen Mirror layers keep their settings of a display that got another name. */
void OpenRGB3DSpatialTab::RenameScreenMirrorDisplay(const std::string& from, const std::string& to)
{
    for(const std::unique_ptr<EffectInstance3D>& layer : effect_stack)
    {
        if(layer->effect_class_name != "ScreenMirror")
        {
            continue;
        }
        nlohmann::json settings = layer->effect ? layer->effect->SaveSettings() : layer->saved_settings;
        if(!settings.contains("monitor_settings") || !settings["monitor_settings"].contains(from))
        {
            continue;
        }
        nlohmann::json& displays = settings["monitor_settings"];
        displays[to] = displays[from];
        displays.erase(from);
        if(layer->effect)
        {
            layer->effect->ApplySavedSettings(settings);
            LayerSettingsChanged(*layer);
        }
        else
        {
            layer->saved_settings = settings;
        }
    }
}

DisplayPlane3D* OpenRGB3DSpatialTab::SelectedDisplayPlane() const
{
    return selected_object_.kind == SceneObjectKind::DisplayPlane && selected_object_.index >= 0
               ? display_planes[(size_t)selected_object_.index].get()
               : nullptr;
}

void OpenRGB3DSpatialTab::UpdateDisplayPlanesList()
{
    {
        const QSignalBlocker block(displayPlanesList());
        displayPlanesList()->clear();
        for(const std::unique_ptr<DisplayPlane3D>& plane : display_planes)
        {
            displayPlanesList()->addItem(DisplayPlaneListLabel(*plane));
        }
    }
    displayPlanesEmptyLabel()->setVisible(display_planes.empty());
    RefreshSceneObjectControls();
}

void OpenRGB3DSpatialTab::SyncDisplayPlaneManager()
{
    std::vector<DisplayPlane3D*> plane_ptrs;
    plane_ptrs.reserve(display_planes.size());
    for(const std::unique_ptr<DisplayPlane3D>& plane : display_planes)
    {
        plane_ptrs.push_back(plane.get());
    }
    DisplayPlaneManager::instance()->SetDisplayPlanes(plane_ptrs);
}

void OpenRGB3DSpatialTab::NotifyDisplayPlaneChanged()
{
    viewport->UpdateGizmoPosition();
    viewport->update();
    emit GridLayoutChanged();
}

void OpenRGB3DSpatialTab::addDisplayPlaneClicked()
{
    int number = (int)display_planes.size() + 1;
    while(FreeDisplayPlaneName("Display Plane " + std::to_string(number))
          != "Display Plane " + std::to_string(number))
    {
        ++number;
    }
    const QString suggested_name = QString("Display Plane %1").arg(number);

    DisplayPlaneDialog* form = new DisplayPlaneDialog(this);
    form->setCreateMode();
    form->setCreateDefaults(suggested_name, 1000.0f, 600.0f);
    OpenObjectEditor(form, [this]() { ui->objectCreatorTabPanel->showDisplayPlaneSection(); },
                     [this, suggested_name](QDialog* d) {
        DisplayPlaneDialog& dialog = *static_cast<DisplayPlaneDialog*>(d);

        std::string full_name = dialog.name().toStdString();
        if(full_name.empty())
        {
            full_name = suggested_name.toStdString();
        }
        full_name = FreeDisplayPlaneName(full_name);

        std::unique_ptr<DisplayPlane3D> plane = std::make_unique<DisplayPlane3D>(full_name);
        plane->SetWidthMM(dialog.widthMm());
        plane->SetHeightMM(dialog.heightMm());
        plane->SetCaptureSourceId(dialog.captureSourceId());
        plane->SetCaptureLabel(dialog.captureSourceLabel());
        plane->SetVisible(false);

        plane->GetTransform().position = {MMToGridUnits(manual_room_width * 0.5f, kWorldUnitMm),
                                          MMToGridUnits(manual_room_height * 0.5f, kWorldUnitMm),
                                          MMToGridUnits(manual_room_depth * 0.5f, kWorldUnitMm)};
        plane->SetReferencePointIndex(AddReferencePoint(full_name + " Reference", REF_POINT_MONITOR, 0x00FF00));
        display_planes.push_back(std::move(plane));

        const SceneObject object{SceneObjectKind::DisplayPlane, (int)display_planes.size() - 1};
        SyncReferencePointOf(object);
        UpdateDisplayPlanesList();
        UpdateReferencePointsList();
        UpdateAvailableControllersList();
        SelectAvailableControllerEntry(EntryDisplayPlane, display_planes.back()->GetId());
        SelectSceneObject(object);
        SetLayoutDirty();
        NotifyDisplayPlaneChanged();
    });
}

void OpenRGB3DSpatialTab::EditDisplayPlane(int plane_index)
{
    DisplayPlane3D* plane = display_planes[(size_t)plane_index].get();
    DisplayPlaneDialog* form = new DisplayPlaneDialog(this);
    form->setEditMode();
    form->loadFrom(*plane);

    OpenObjectEditor(form, [this]() { ui->objectCreatorTabPanel->showDisplayPlaneSection(); },
                     [this, plane](QDialog* d) {
        DisplayPlaneDialog& dialog = *static_cast<DisplayPlaneDialog*>(d);
        /* The plane may have been deleted while the form was open. */
        int plane_index = -1;
        for(size_t i = 0; i < display_planes.size(); ++i)
        {
            if(display_planes[i].get() == plane)
            {
                plane_index = (int)i;
            }
        }
        if(plane_index < 0)
        {
            return;
        }

        std::string name = dialog.name().toStdString();
        if(name.empty())
        {
            name = plane->GetName();
        }

        name = FreeDisplayPlaneName(name, plane);
        const std::string old_name = plane->GetName();
        plane->SetName(name);
        if(name != old_name)
        {
            RenameScreenMirrorDisplay(old_name, name);
        }
        plane->SetWidthMM(dialog.widthMm());
        plane->SetHeightMM(dialog.heightMm());
        plane->SetCaptureSourceId(dialog.captureSourceId());
        plane->SetCaptureLabel(dialog.captureSourceLabel());

        const SceneObject object{SceneObjectKind::DisplayPlane, plane_index};
        const int ref_index = ReferencePointOf(object);
        if(ref_index >= 0)
        {
            reference_points[(size_t)ref_index]->SetName(name + " Reference");
        }
        scene_controllers_.setTextAt(SceneRowOf(object), SceneEntryText(object));
        SetLayoutDirty();
        UpdateDisplayPlanesList();
        UpdateReferencePointsList();
        UpdateAvailableControllersList();
        SelectSceneObject(object);
        NotifyDisplayPlaneChanged();
    });
}

void OpenRGB3DSpatialTab::removeDisplayPlaneClicked()
{
    const SceneObject object = selected_object_;
    if(object.kind != SceneObjectKind::DisplayPlane)
    {
        return;
    }
    SelectSceneObject({});
    scene_controllers_.removeAt(SceneRowOf(object));
    EraseReferencePoint(ReferencePointOf(object));
    display_planes.erase(display_planes.begin() + object.index);
    UpdateDisplayPlanesList();
    SceneListChanged();
}

void OpenRGB3DSpatialTab::FillDisplayPlaneCaptureCombo(QComboBox* combo,
                                                      const std::string& prefer_source_id,
                                                      bool suggest_if_empty)
{
    std::vector<std::string> used_ids;
    for(const std::unique_ptr<DisplayPlane3D>& plane : display_planes)
    {
        if(!plane->GetCaptureSourceId().empty())
        {
            used_ids.push_back(plane->GetCaptureSourceId());
        }
    }
    ::FillDisplayPlaneCaptureCombo(combo,
                                   prefer_source_id,
                                   used_ids,
                                   suggest_if_empty ? CaptureComboEmptyPolicy::SelectSuggested
                                                    : CaptureComboEmptyPolicy::SelectNone);
}

void OpenRGB3DSpatialTab::SyncDisplayPlaneCaptureCombos()
{
    DisplayPlane3D* plane = SelectedDisplayPlane();
    const bool has_plane = plane != nullptr;
    const std::string prefer = has_plane ? plane->GetCaptureSourceId() : std::string();

    auto sync_one = [&](QComboBox* combo, QPushButton* refresh) {
        combo->setEnabled(has_plane);
        refresh->setEnabled(has_plane);
        if(!has_plane)
        {
            QSignalBlocker block(combo);
            combo->clear();
            combo->addItem(QStringLiteral("(None)"), QString());
            return;
        }
        FillDisplayPlaneCaptureCombo(combo, prefer, false);
    };

    sync_one(displayPlaneCaptureCombo(), displayPlaneCaptureRefreshButton());
    sync_one(ui->sceneObjectEditHostPanel->displayPlaneCaptureCombo(),
             ui->sceneObjectEditHostPanel->displayPlaneCaptureRefreshButton());
}

void OpenRGB3DSpatialTab::displayPlaneCaptureComboChanged()
{
    DisplayPlane3D* plane = SelectedDisplayPlane();
    QComboBox* combo = qobject_cast<QComboBox*>(sender());
    if(!plane || !combo)
    {
        return;
    }
    ApplyCaptureComboToPlane(plane, combo);
    SetLayoutDirty();
    UpdateDisplayPlanesList();
    NotifyDisplayPlaneChanged();
}

void OpenRGB3DSpatialTab::refreshDisplayPlaneCaptureComboClicked()
{
    SyncDisplayPlaneCaptureCombos();
}

