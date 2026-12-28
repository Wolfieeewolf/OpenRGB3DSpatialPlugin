// SPDX-License-Identifier: GPL-2.0-or-later

/* The selected thing in the room (device, reference point, display plane or prop): selecting it
   in the 3D view, the scene cards or the Object Creator lists, moving it, adding and removing it. */

#include "OpenRGB3DSpatialTab.h"
#include "ControllerLayout3D.h"
#include "GridSpaceUtils.h"
#include "LEDViewport3D.h"
#include "ControllerDisplayUtils.h"
#include "ListIndex.h"
#include "ZoneGrid3D.h"
#include "ObjectCreatorTabPanel.h"
#include "SceneObjectEditHostPanel.h"
#include "SceneTransformPanel.h"
#include "SpatialControllerCardList.h"
#include "ui_OpenRGB3DSpatialTab.h"

#include <QFont>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <algorithm>

static void ShowListRow(QListWidget* list, int row)
{
    const QSignalBlocker block(list);
    list->setCurrentRow(row);
}

/** The list leaves out the points that belong to a device, screen or prop, so rows aren't indexes. */
static int ReferencePointOfRow(const QListWidget* list, int row)
{
    const QListWidgetItem* item = list->item(row);
    return item ? item->data(Qt::UserRole).toInt() : -1;
}

static int RowOfReferencePoint(const QListWidget* list, int point)
{
    for(int row = 0; row < list->count(); ++row)
    {
        if(ReferencePointOfRow(list, row) == point)
        {
            return row;
        }
    }
    return -1;
}

static float& AxisOf(Vector3D& v, int axis)
{
    return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
}

static float& AxisOf(Rotation3D& r, int axis)
{
    return axis == 0 ? r.x : axis == 1 ? r.y : r.z;
}

Transform3D* OpenRGB3DSpatialTab::TransformOf(const SceneObject& object)
{
    const size_t i = (size_t)object.index;
    if(object.index < 0)
    {
        return nullptr;
    }
    switch(object.kind)
    {
        case SceneObjectKind::Device:
            return i < controller_transforms.size() ? &controller_transforms[i]->transform : nullptr;
        case SceneObjectKind::ReferencePoint:
            return i < reference_points.size() ? &reference_points[i]->GetTransform() : nullptr;
        case SceneObjectKind::DisplayPlane:
            return i < display_planes.size() ? &display_planes[i]->GetTransform() : nullptr;
        case SceneObjectKind::SceneProp:
            return i < scene_props_.size() ? &scene_props_[i]->GetTransform() : nullptr;
        case SceneObjectKind::None:
            break;
    }
    return nullptr;
}

bool OpenRGB3DSpatialTab::IsInView(const SceneObject& object) const
{
    const size_t i = (size_t)object.index;
    switch(object.kind)
    {
        case SceneObjectKind::Device:
            return !controller_transforms[i]->hidden_by_virtual;
        case SceneObjectKind::ReferencePoint:
            return reference_points[i]->IsVisible();
        case SceneObjectKind::DisplayPlane:
            return display_planes[i]->IsVisible();
        case SceneObjectKind::SceneProp:
            return scene_props_[i]->IsVisible();
        case SceneObjectKind::None:
            break;
    }
    return false;
}

int OpenRGB3DSpatialTab::ReferencePointOf(const SceneObject& object) const
{
    int ref_index = -1;
    switch(object.kind)
    {
        case SceneObjectKind::Device:
            ref_index = controller_transforms[(size_t)object.index]->linked_reference_point_index;
            break;
        case SceneObjectKind::DisplayPlane:
            ref_index = display_planes[(size_t)object.index]->GetReferencePointIndex();
            break;
        case SceneObjectKind::SceneProp:
            ref_index = scene_props_[(size_t)object.index]->GetReferencePointIndex();
            break;
        case SceneObjectKind::ReferencePoint:
        case SceneObjectKind::None:
            break;
    }
    return ref_index < (int)reference_points.size() ? ref_index : -1;
}

SceneObject OpenRGB3DSpatialTab::OwnerOfReferencePoint(int ref_index) const
{
    if(ref_index < 0)
    {
        return {};
    }
    for(int i = 0; i < (int)controller_transforms.size(); i++)
    {
        if(controller_transforms[i]->linked_reference_point_index == ref_index)
        {
            return {SceneObjectKind::Device, i};
        }
    }
    for(int i = 0; i < (int)display_planes.size(); i++)
    {
        if(display_planes[i]->GetReferencePointIndex() == ref_index)
        {
            return {SceneObjectKind::DisplayPlane, i};
        }
    }
    for(int i = 0; i < (int)scene_props_.size(); i++)
    {
        if(scene_props_[i]->GetReferencePointIndex() == ref_index)
        {
            return {SceneObjectKind::SceneProp, i};
        }
    }
    return {};
}

SpatialControllerEntryKey OpenRGB3DSpatialTab::SceneEntryKey(const SceneObject& object) const
{
    switch(object.kind)
    {
        case SceneObjectKind::ReferencePoint:
            return {EntryReferencePoint, object.index};
        case SceneObjectKind::DisplayPlane:
            return {EntryDisplayPlane, display_planes[(size_t)object.index]->GetId()};
        case SceneObjectKind::SceneProp:
            return {EntrySceneProp, scene_props_[(size_t)object.index]->GetId()};
        case SceneObjectKind::Device:
        case SceneObjectKind::None:
            break;
    }
    return {};
}

QString OpenRGB3DSpatialTab::SceneEntryText(const SceneObject& object) const
{
    switch(object.kind)
    {
        case SceneObjectKind::ReferencePoint:
            return QStringLiteral("[Ref Point] ") + QString::fromStdString(reference_points[(size_t)object.index]->GetName());
        case SceneObjectKind::DisplayPlane:
            return QStringLiteral("[Display] ") + QString::fromStdString(display_planes[(size_t)object.index]->GetName());
        case SceneObjectKind::SceneProp:
            return QStringLiteral("[Prop] ") + QString::fromStdString(scene_props_[(size_t)object.index]->GetName());
        case SceneObjectKind::Device:
            return ControllerDisplay::PlacedDeviceEntry(*controller_transforms[(size_t)object.index]);
        case SceneObjectKind::None:
            break;
    }
    return QString();
}

int OpenRGB3DSpatialTab::SceneRowOf(const SceneObject& object) const
{
    if(object.kind == SceneObjectKind::None)
    {
        return -1;
    }
    if(object.kind != SceneObjectKind::Device)
    {
        return scene_controllers_.findKey(SceneEntryKey(object));
    }
    int device = 0;
    for(int row = 0; row < scene_controllers_.count(); row++)
    {
        if(!scene_controllers_.hasKey(row) && device++ == object.index)
        {
            return row;
        }
    }
    return -1;
}

SceneObject OpenRGB3DSpatialTab::SceneObjectOfRow(int row) const
{
    if(row < 0 || row >= scene_controllers_.count())
    {
        return {};
    }
    if(!scene_controllers_.hasKey(row))
    {
        int device = 0;
        for(int before = 0; before < row; before++)
        {
            device += scene_controllers_.hasKey(before) ? 0 : 1;
        }
        return {SceneObjectKind::Device, device};
    }
    const SpatialControllerEntryKey key = scene_controllers_.keyAt(row);
    switch(key.first)
    {
        case EntryReferencePoint:
            return {SceneObjectKind::ReferencePoint, key.second};
        case EntryDisplayPlane:
            return {SceneObjectKind::DisplayPlane, FindDisplayPlaneIndexById(key.second)};
        case EntrySceneProp:
            return {SceneObjectKind::SceneProp, FindScenePropIndexById(key.second)};
        default:
            return {};
    }
}

void OpenRGB3DSpatialTab::SelectSceneObject(SceneObject object)
{
    if(object.kind == SceneObjectKind::ReferencePoint)
    {
        const SceneObject owner = OwnerOfReferencePoint(object.index);
        if(owner.kind != SceneObjectKind::None)
        {
            object = owner;   /* its reference point goes where it goes */
        }
    }
    if(!TransformOf(object))
    {
        object = {};
    }
    selected_object_ = object;

    /* Only when it differs, so a group of devices, the room or an effect's box stays selected. */
    const SceneObject in_view = IsInView(object) ? object : SceneObject();
    if(viewport->SelectedObject() != in_view)
    {
        viewport->SelectObject(in_view);
    }
    sceneControllerCards()->setSelectedSceneRow(SceneRowOf(object));
    RefreshSceneObjectControls();
}

void OpenRGB3DSpatialTab::RefreshSceneObjectControls()
{
    const SceneObjectKind kind = selected_object_.kind;
    const int point = kind == SceneObjectKind::ReferencePoint ? selected_object_.index : -1;
    const int plane = kind == SceneObjectKind::DisplayPlane ? selected_object_.index : -1;
    const int prop  = kind == SceneObjectKind::SceneProp ? selected_object_.index : -1;

    ShowListRow(referencePointsList(), RowOfReferencePoint(referencePointsList(), point));
    editReferencePointButton()->setEnabled(point >= 0);
    removeRefPointButton()->setEnabled(point >= 0);
    ShowListRow(displayPlanesList(), plane);
    editDisplayPlaneButton()->setEnabled(plane >= 0);
    removeDisplayPlaneButton()->setEnabled(plane >= 0);
    ShowListRow(scenePropsList(), prop);
    editScenePropButton()->setEnabled(prop >= 0);
    removeScenePropButton()->setEnabled(prop >= 0);
    SyncDisplayPlaneCaptureCombos();

    const Transform3D* transform = TransformOf(selected_object_);
    SceneTransformPanel* panel = ui->sceneObjectEditHostPanel->transformPanel();
    panel->setControlsEnabled(transform != nullptr);
    if(transform)
    {
        panel->showTransform(*transform);
    }

    UpdateSelectionInfo();
    if(IsSceneObjectEditTabActive())
    {
        if(transform)
        {
            ui->sceneObjectEditHostPanel->showSelectedObject();
        }
        else
        {
            HideSceneObjectEditPanel();
        }
    }
}

void OpenRGB3DSpatialTab::viewportObjectSelected()
{
    SelectSceneObject(viewport->SelectedObject());
    if(selected_object_.kind != SceneObjectKind::None)
    {
        ShowSceneObjectEditPanel();
    }
}

void OpenRGB3DSpatialTab::viewportObjectDragged()
{
    if(const Transform3D* transform = TransformOf(viewport->SelectedObject()))
    {
        ui->sceneObjectEditHostPanel->transformPanel()->showTransform(*transform);
    }
}

void OpenRGB3DSpatialTab::viewportObjectMoved()
{
    viewportObjectDragged();
    SceneObjectMoved(viewport->SelectedObject());
}

void OpenRGB3DSpatialTab::sceneCardSelected(int scene_list_row)
{
    SelectSceneObject(SceneObjectOfRow(scene_list_row));
}

void OpenRGB3DSpatialTab::sceneCardEdit(int scene_list_row)
{
    SelectSceneObject(SceneObjectOfRow(scene_list_row));
    ShowSceneObjectEditPanel();
}

void OpenRGB3DSpatialTab::sceneCardRemove(int scene_list_row)
{
    RemoveFromScene(SceneObjectOfRow(scene_list_row));
}

void OpenRGB3DSpatialTab::referencePointsListSelectionChanged(int row)
{
    SelectSceneObject({SceneObjectKind::ReferencePoint, ReferencePointOfRow(referencePointsList(), row)});
}

void OpenRGB3DSpatialTab::displayPlanesListSelectionChanged(int row)
{
    SelectSceneObject({SceneObjectKind::DisplayPlane, row});
}

void OpenRGB3DSpatialTab::scenePropsListSelectionChanged(int row)
{
    SelectSceneObject({SceneObjectKind::SceneProp, row});
}

void OpenRGB3DSpatialTab::UpdateSelectionInfo()
{
    const size_t device_count = viewport->GetSelectedControllers().size();
    QString text = tr("No selection");
    bool    none = false;
    if(viewport->IsRoomViewportSelected())
    {
        text = tr("Selected: Room (viewport spin)");
    }
    else if(device_count > 1)
    {
        text = tr("Selected: %1 controllers").arg(device_count);
    }
    else
    {
        switch(selected_object_.kind)
        {
            case SceneObjectKind::Device:         text = tr("Selected: 1 controller"); break;
            case SceneObjectKind::ReferencePoint: text = tr("Selected: Reference point"); break;
            case SceneObjectKind::DisplayPlane:   text = tr("Selected: Display plane"); break;
            case SceneObjectKind::SceneProp:      text = tr("Selected: Scene prop"); break;
            case SceneObjectKind::None:           none = true; break;
        }
    }
    selectionInfoLabel()->setText(text);

    QFont font = selectionInfoLabel()->font();
    font.setBold(true);
    font.setItalic(none);
    selectionInfoLabel()->setFont(font);
}

void OpenRGB3DSpatialTab::ScenePositionAxisLimitsMm(int axis, double& min_mm, double& max_mm) const
{
    min_mm = 0.0;
    max_mm = std::max(100.0f, axis == 0 ? manual_room_width : axis == 1 ? manual_room_height : manual_room_depth);
}

void OpenRGB3DSpatialTab::ApplyScenePositionAbsoluteMm(int axis, double value_mm)
{
    if(Transform3D* transform = TransformOf(selected_object_))
    {
        AxisOf(transform->position, axis) = MMToGridUnits((float)value_mm, kWorldUnitMm);
        SceneObjectMoved(selected_object_);
    }
}

void OpenRGB3DSpatialTab::ApplyRotationComponent(int axis, double degrees)
{
    if(Transform3D* transform = TransformOf(selected_object_))
    {
        AxisOf(transform->rotation, axis) = (float)degrees;
        SceneObjectMoved(selected_object_);
    }
}

void OpenRGB3DSpatialTab::SyncReferencePointOf(const SceneObject& object)
{
    if(object.kind == SceneObjectKind::Device)
    {
        SyncControllerLinkedReferencePoint(object.index);
        return;
    }
    const int ref_index = ReferencePointOf(object);
    if(ref_index >= 0)
    {
        const Transform3D* transform = TransformOf(object);
        reference_points[(size_t)ref_index]->SetPosition(transform->position);
        reference_points[(size_t)ref_index]->SetRotation(transform->rotation);
    }
}

void OpenRGB3DSpatialTab::SceneObjectMoved(const SceneObject& object)
{
    if(!TransformOf(object))
    {
        return;
    }
    if(object.kind == SceneObjectKind::Device)
    {
        ControllerTransform* device = controller_transforms[(size_t)object.index].get();
        ControllerLayout3D::MarkWorldPositionsDirty(device);
        ControllerLayout3D::UpdateWorldPositions(device);
    }
    SyncReferencePointOf(object);

    viewport->UpdateGizmoPosition();
    viewport->update();
    if(effect_running)
    {
        RenderEffectStack();
    }
    SetLayoutDirty();
    emit GridLayoutChanged();
}

int OpenRGB3DSpatialTab::AddReferencePoint(const std::string& name, ReferencePointType type, RGBColor color)
{
    std::unique_ptr<VirtualReferencePoint3D> point = std::make_unique<VirtualReferencePoint3D>(name, type, 0.0f, 0.0f, 0.0f);
    point->SetDisplayColor(color);
    point->SetVisible(false);
    reference_points.push_back(std::move(point));
    return (int)reference_points.size() - 1;
}

void OpenRGB3DSpatialTab::SelectedObjectErased(SceneObjectKind kind, int index)
{
    if(selected_object_.kind == kind)
    {
        selected_object_.index = IndexAfterErase(selected_object_.index, index);
        if(selected_object_.index < 0)
        {
            selected_object_ = {};
        }
    }
}

void OpenRGB3DSpatialTab::EraseReferencePoint(int ref_index)
{
    if(ref_index < 0 || ref_index >= (int)reference_points.size())
    {
        return;
    }
    for(const std::unique_ptr<ControllerTransform>& device : controller_transforms)
    {
        device->linked_reference_point_index = IndexAfterErase(device->linked_reference_point_index, ref_index);
    }
    for(const std::unique_ptr<DisplayPlane3D>& plane : display_planes)
    {
        plane->SetReferencePointIndex(IndexAfterErase(plane->GetReferencePointIndex(), ref_index));
    }
    for(const std::unique_ptr<SceneProp3D>& prop : scene_props_)
    {
        prop->SetReferencePointIndex(IndexAfterErase(prop->GetReferencePointIndex(), ref_index));
    }
    scene_controllers_.removeAt(scene_controllers_.findKey({EntryReferencePoint, ref_index}));
    for(int row = 0; row < scene_controllers_.count(); row++)
    {
        const SpatialControllerEntryKey key = scene_controllers_.keyAt(row);
        if(key.first == EntryReferencePoint && key.second > ref_index)
        {
            scene_controllers_.setKeyAt(row, {EntryReferencePoint, key.second - 1});
        }
    }
    SelectedObjectErased(SceneObjectKind::ReferencePoint, ref_index);
    {
        /* The Spatial Anchor list counts them too. Losing the picked one goes back to Automatic. */
        QComboBox* const anchors = effectOriginCombo();
        const QSignalBlocker block(anchors);
        const int entry = anchors->findData(ref_index);
        if(anchors->currentIndex() == entry)
        {
            anchors->setCurrentIndex(0);
        }
        anchors->removeItem(entry);
        for(int i = 0; i < anchors->count(); i++)
        {
            anchors->setItemData(i, IndexAfterErase(anchors->itemData(i).toInt(), ref_index));
        }
    }
    reference_points.erase(reference_points.begin() + ref_index);
    UpdateReferencePointsList();
}

void OpenRGB3DSpatialTab::EraseDevice(int transform_index)
{
    const SceneObject device{SceneObjectKind::Device, transform_index};
    if(!TransformOf(device))
    {
        return;
    }
    if(!viewport->GetSelectedControllers().empty())
    {
        viewport->ClearSelection();   /* its indexes are about to change */
    }
    scene_controllers_.removeAt(SceneRowOf(device));
    EraseReferencePoint(ReferencePointOf(device));
    SelectedObjectErased(SceneObjectKind::Device, transform_index);

    /* Zones and layers name devices by their place in the list. */
    zone_manager->ControllerErased(transform_index);
    for(const std::unique_ptr<EffectInstance3D>& layer : effect_stack)
    {
        layer->effect->ControllerErased(transform_index);
        if(layer->zone_index <= kDeviceTargetBase)
        {
            const int index = IndexAfterErase(kDeviceTargetBase - layer->zone_index, transform_index);
            layer->zone_index = index < 0 ? -1 : kDeviceTargetBase - index;
        }
    }
    if(current_effect_ui)
    {
        current_effect_ui->ControllerErased(transform_index);
    }
    controller_transforms.erase(controller_transforms.begin() + transform_index);
}

void OpenRGB3DSpatialTab::SceneListChanged()
{
    int device = 0;
    for(int row = 0; row < scene_controllers_.count(); row++)
    {
        if(!scene_controllers_.hasKey(row))
        {
            scene_controllers_.setTextAt(row, SceneEntryText({SceneObjectKind::Device, device++}));
        }
    }
    RefreshHiddenControllerStates();
    viewport->SetControllerTransforms(&controller_transforms);
    SetLayoutDirty();
    UpdateAvailableControllersList();
    UpdateZonesList();
    UpdateEffectZoneCombo();
    UpdateEffectStackList();
    SelectSceneObject(selected_object_);
    emit GridLayoutChanged();
}

void OpenRGB3DSpatialTab::ShowInScene(const SceneObject& object)
{
    if(!TransformOf(object) || OwnerOfReferencePoint(object.kind == SceneObjectKind::ReferencePoint ? object.index : -1).kind
                                   != SceneObjectKind::None)
    {
        return;
    }
    SetInView(object, true);
    SyncReferencePointOf(object);
    if(SceneRowOf(object) < 0)
    {
        scene_controllers_.append(SceneEntryText(object), SceneEntryKey(object));
    }
    selected_object_ = object;
    SceneListChanged();
}

void OpenRGB3DSpatialTab::SetInView(const SceneObject& object, bool visible)
{
    switch(object.kind)
    {
        case SceneObjectKind::ReferencePoint:
            reference_points[(size_t)object.index]->SetVisible(visible);
            break;
        case SceneObjectKind::DisplayPlane:
            display_planes[(size_t)object.index]->SetVisible(visible);
            break;
        case SceneObjectKind::SceneProp:
            scene_props_[(size_t)object.index]->SetVisible(visible);
            break;
        case SceneObjectKind::Device:
        case SceneObjectKind::None:
            break;
    }
    const int ref_index = ReferencePointOf(object);
    if(ref_index >= 0)
    {
        reference_points[(size_t)ref_index]->SetVisible(visible);
    }
}

void OpenRGB3DSpatialTab::RemoveFromScene(const SceneObject& object)
{
    if(!TransformOf(object))
    {
        return;
    }
    if(object.kind == SceneObjectKind::Device)
    {
        EraseDevice(object.index);
        RefreshMappedLightsAnchor();
    }
    else
    {
        SetInView(object, false);
        scene_controllers_.removeAt(SceneRowOf(object));
        if(selected_object_ == object)
        {
            selected_object_ = {};
        }
    }
    SceneListChanged();
}

void OpenRGB3DSpatialTab::clearAllClicked()
{
    SelectSceneObject({});
    for(int i = (int)controller_transforms.size() - 1; i >= 0; i--)
    {
        EraseDevice(i);
    }
    for(int i = 0; i < (int)reference_points.size(); i++)
    {
        SetInView({SceneObjectKind::ReferencePoint, i}, false);
    }
    for(int i = 0; i < (int)display_planes.size(); i++)
    {
        SetInView({SceneObjectKind::DisplayPlane, i}, false);
    }
    for(int i = 0; i < (int)scene_props_.size(); i++)
    {
        SetInView({SceneObjectKind::SceneProp, i}, false);
    }
    scene_controllers_.clear();
    RefreshMappedLightsAnchor();
    SceneListChanged();
}

int OpenRGB3DSpatialTab::settingsStackIndex() const
{
    return ui->rightStacked->indexOf(ui->settingsTabs);
}

bool OpenRGB3DSpatialTab::IsSceneObjectEditTabActive() const
{
    return ui->rightStacked->currentIndex() == settingsStackIndex()
        && ui->settingsTabs->currentWidget() == ui->sceneObjectEditTabScroll;
}

void OpenRGB3DSpatialTab::ShowSceneObjectEditPanel()
{
    if(!IsSceneObjectEditTabActive())
    {
        right_stack_before_edit_  = ui->rightStacked->currentIndex();
        settings_tab_before_edit_ = ui->settingsTabs->currentWidget() == ui->sceneObjectEditTabScroll
                                        ? 0 : ui->settingsTabs->currentIndex();
        ui->rightStacked->setCurrentIndex(settingsStackIndex());
        ui->settingsTabs->setCurrentWidget(ui->sceneObjectEditTabScroll);
    }
    ui->sceneObjectEditHostPanel->showSelectedObject();
}

void OpenRGB3DSpatialTab::HideSceneObjectEditPanel()
{
    if(IsSceneObjectEditTabActive())
    {
        ui->settingsTabs->setCurrentIndex(settings_tab_before_edit_);
        if(right_stack_before_edit_ >= 0)
        {
            ui->rightStacked->setCurrentIndex(right_stack_before_edit_);
        }
    }
}

void OpenRGB3DSpatialTab::EditSelectedSceneObject()
{
    switch(selected_object_.kind)
    {
        case SceneObjectKind::Device:
        {
            const int library_index =
                IndexOfVirtualController(controller_transforms[(size_t)selected_object_.index]->virtual_controller);
            if(library_index >= 0)
            {
                FocusObjectCreatorTab();
                ui->objectCreatorTabPanel->showCustomControllerSection();
                customControllersList()->setCurrentRow(library_index);
                editCustomControllerClicked();
            }
            break;
        }
        case SceneObjectKind::ReferencePoint:
            EditReferencePoint(selected_object_.index);
            break;
        case SceneObjectKind::DisplayPlane:
            EditDisplayPlane(selected_object_.index);
            break;
        case SceneObjectKind::SceneProp:
            EditSceneProp(selected_object_.index);
            break;
        case SceneObjectKind::None:
            break;
    }
}

const ControllerTransform* OpenRGB3DSpatialTab::SelectedDevice() const
{
    return selected_object_.kind == SceneObjectKind::Device && selected_object_.index >= 0
               ? controller_transforms[(size_t)selected_object_.index].get()
               : nullptr;
}
