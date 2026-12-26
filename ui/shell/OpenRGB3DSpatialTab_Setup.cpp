// SPDX-License-Identifier: GPL-2.0-or-later

#include "OpenRGB3DSpatialTab.h"
#include "SetupWizardDialog.h"
#include "ui_OpenRGB3DSpatialTab.h"
#include "ControllerDisplayUtils.h"
#include "SpatialTabLedHelpers.h"
#include "SpatialControllerCardList.h"
#include "SpatialControllerEntryKey.h"
#include "DisplayPlaneManager.h"
#include "ScreenCaptureManager.h"
#include "ScreenMirror.h"
#include "ControllerLayout3D.h"
#include "PluginLog.h"
#include "CustomControllerDialog.h"
#include "PluginUiUtils.h"
#include "RGBController/RGBController.h"
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QPalette>
#include <algorithm>
#include <memory>
#include <vector>

void OpenRGB3DSpatialTab::SetObjectCreatorStatus(const QString& message, bool is_error)
{
    objectCreatorStatusLabel()->setText(message);
    QPalette pal = objectCreatorStatusLabel()->palette();
    QPalette app_palette = QApplication::palette(objectCreatorStatusLabel());
    pal.setColor(QPalette::WindowText, app_palette.color(is_error ? QPalette::BrightText : QPalette::Link));
    objectCreatorStatusLabel()->setPalette(pal);
}

void OpenRGB3DSpatialTab::LoadDevices()
{
    UpdateAvailableControllersList();
    RebindCustomControllerDeviceMappings();
}

void OpenRGB3DSpatialTab::UpdateAvailableControllersList()
{
    available_controllers_.clear();

    std::vector<RGBControllerInterface*> controllers = resource_manager->GetRGBControllers();

    std::unordered_set<const VirtualController3D*> virtuals_in_scene;
    for(const std::unique_ptr<ControllerTransform>& device : controller_transforms)
    {
        if(device->virtual_controller)
        {
            virtuals_in_scene.insert(device->virtual_controller);
        }
    }

    for(unsigned int i = 0; i < controllers.size(); i++)
    {
        /* Hidden in OpenRGB: OpenRGB leaves it out of its device list, so does the plugin
           (devices already placed keep working, as OpenRGB keeps controlling them). */
        if(controllers[i]->GetHidden())
        {
            continue;
        }
        const int unassigned_zones = GetUnassignedZoneCount(controllers[i]);
        const int unassigned_leds  = GetUnassignedLEDCount(controllers[i]);

        if(unassigned_leds > 0)
        {
            const QString title = ControllerDisplay::FormatRgbControllerTitle(controllers[i]);
            const QString subtitle =
                QString("%1 %2 · %3 %4 free")
                    .arg(unassigned_zones)
                    .arg(unassigned_zones == 1 ? QStringLiteral("zone") : QStringLiteral("zones"))
                    .arg(unassigned_leds)
                    .arg(unassigned_leds == 1 ? QStringLiteral("LED") : QStringLiteral("LEDs"));
            available_controllers_.append(title, qMakePair(static_cast<int>(i), -1), subtitle);
        }
    }

    const bool show_undetected = ShowUndetectedAvailableControllers();
    for(unsigned int i = 0; i < virtual_controllers.size(); i++)
    {
        const VirtualController3D* virtual_ctrl = virtual_controllers[i].get();
        if(virtuals_in_scene.find(virtual_ctrl) != virtuals_in_scene.end())
        {
            continue;
        }

        const bool undetected = CustomControllerHasUndetectedDevices(virtual_ctrl);
        if(undetected && !show_undetected)
        {
            continue;
        }

        const QString title = QString("[Custom] ") + QString::fromStdString(virtual_ctrl->GetName());
        const QString subtitle =
            undetected ? QStringLiteral("Devices not detected") : QString();
        available_controllers_.append(title, qMakePair((int)EntryCustomController, static_cast<int>(i)), subtitle);
    }

    std::vector<SceneObject> objects;
    for(int i = 0; i < (int)reference_points.size(); i++)
    {
        if(OwnerOfReferencePoint(i).kind == SceneObjectKind::None)
        {
            objects.push_back({SceneObjectKind::ReferencePoint, i});
        }
    }
    for(int i = 0; i < (int)display_planes.size(); i++)
    {
        objects.push_back({SceneObjectKind::DisplayPlane, i});
    }
    for(int i = 0; i < (int)scene_props_.size(); i++)
    {
        objects.push_back({SceneObjectKind::SceneProp, i});
    }
    for(const SceneObject& object : objects)
    {
        if(!IsInView(object))
        {
            available_controllers_.append(SceneEntryText(object), SceneEntryKey(object));
        }
    }

    UpdateCustomControllersList();

    availableControllerCards()->rebuildAvailable(this);
    sceneControllerCards()->rebuildInScene(this);
}

bool OpenRGB3DSpatialTab::ShowUndetectedAvailableControllers() const
{
    return ui->availableControllersPanel->showUndetectedControllers();
}

void OpenRGB3DSpatialTab::LoadDefaultLedSpacingFromSettings()
{
    default_led_spacing_x_ = 10.0f;
    default_led_spacing_y_ = 10.0f;
    default_led_spacing_z_ = 10.0f;

    try
    {
        const nlohmann::json settings = GetPluginSettings();
        if(settings.contains("LEDSpacing"))
        {
            const nlohmann::json& s = settings["LEDSpacing"];
            default_led_spacing_x_ = (float)std::max(0.0, std::min(1000.0, (double)s.value("X", 10.0)));
            default_led_spacing_y_ = (float)std::max(0.0, std::min(1000.0, (double)s.value("Y", 10.0)));
            default_led_spacing_z_ = (float)std::max(0.0, std::min(1000.0, (double)s.value("Z", 10.0)));
        }
    }
    catch(const std::exception& e)
    {
        LOG_WARNING("[OpenRGB3DSpatialPlugin] Failed to load LED spacing settings: %s", e.what());
    }
}

void OpenRGB3DSpatialTab::GetSuggestedSpacingForAvailableRgb(int controller_index,
                                                           float& x_mm,
                                                           float& y_mm,
                                                           float& z_mm) const
{
    x_mm = default_led_spacing_x_ < 0.001f ? kWorldUnitMm : default_led_spacing_x_;
    y_mm = default_led_spacing_y_;
    z_mm = default_led_spacing_z_;

    /* A device with a part already in the scene: the rest of it goes in at the same spacing. */
    const std::vector<RGBControllerInterface*> controllers = resource_manager->GetRGBControllers();
    if(controller_index >= 0 && controller_index < (int)controllers.size())
    {
        TryGetCanonicalPhysicalSpacing(controller_transforms, controllers[(size_t)controller_index], x_mm, y_mm, z_mm);
    }
}

void OpenRGB3DSpatialTab::SetTransformLightOutputLm(int transform_index, float lm)
{
    if(transform_index < 0 || transform_index >= (int)controller_transforms.size())
    {
        return;
    }
    controller_transforms[(size_t)transform_index]->light_output_lm = std::max(0.0f, lm);
    SetLayoutDirty();
    viewport->update();
}

void OpenRGB3DSpatialTab::ApplyLedSpacingToTransform(int transform_index, float x_mm, float y_mm, float z_mm)
{
    if(transform_index < 0 || transform_index >= (int)controller_transforms.size())
    {
        return;
    }

    ControllerTransform* ctrl = controller_transforms[transform_index].get();

    ctrl->led_spacing_mm_x = x_mm;
    ctrl->led_spacing_mm_y = y_mm;
    ctrl->led_spacing_mm_z = z_mm;

    if(ctrl->virtual_controller)
    {
        ctrl->virtual_controller->SetSpacing(x_mm, y_mm, z_mm);
        const int controller_index = IndexOfVirtualController(ctrl->virtual_controller);
        if(controller_index >= 0)
        {
            SaveCustomController(static_cast<unsigned int>(controller_index));
        }
    }

    RegenerateLEDPositions(*ctrl);
    SyncControllerLinkedReferencePoint(transform_index);

    SetLayoutDirty();

    viewport->SetControllerTransforms(&controller_transforms);
    viewport->update();

    RefreshSceneObjectControls();
}

void OpenRGB3DSpatialTab::UpdateCustomControllersList()
{
    int selected_row = customControllersList()->currentRow();
    customControllersList()->clear();

    for(unsigned int i = 0; i < virtual_controllers.size(); i++)
    {
        customControllersList()->addItem(QString::fromStdString(virtual_controllers[i]->GetName()));
    }

    customControllersEmptyLabel()->setVisible(customControllersList()->count() == 0);

    if(selected_row >= 0 && selected_row < customControllersList()->count())
    {
        customControllersList()->setCurrentRow(selected_row);
    }

    customControllerSelectionChanged(customControllersList()->currentRow());
}

void OpenRGB3DSpatialTab::customControllerSelectionChanged(int row)
{
    const bool has_selection = (row >= 0);
    editCustomControllerButton()->setEnabled(has_selection);
    exportCustomControllerButton()->setEnabled(has_selection);
    deleteCustomControllerButton()->setEnabled(has_selection);
}

void OpenRGB3DSpatialTab::SelectAvailableControllerEntry(int type_code, int object_index)
{
    availableControllerCards()->setSelectedAvailableKey({type_code, object_index});
}

void OpenRGB3DSpatialTab::OnDeviceListChanged()
{
    LetGoOfLostDevices();   /* first: OpenRGB has deleted those */
    LoadDevices();
    ConnectWaitingDevices();
    if(open_wizard_)
    {
        open_wizard_->DevicesChanged(resource_manager->GetRGBControllers());
    }
    TryResumeProfilePlayback();
}

void OpenRGB3DSpatialTab::PopulateAvailableItemCombo(const SpatialControllerEntryKey& key, int granularity, QComboBox* combo)
{
    combo->clear();

    const int type_code = key.first;
    if(type_code < 0)
    {
        return;
    }

    std::vector<RGBControllerInterface*> controllers = resource_manager->GetRGBControllers();
    if(type_code >= (int)controllers.size())
    {
        return;
    }

    RGBControllerInterface* controller = controllers[type_code];
    if(granularity == 0)
    {
        if(!IsItemInScene(controller, granularity, 0))
        {
            combo->addItem(ControllerDisplay::FormatRgbControllerTitle(controller),
                           QVariant::fromValue(qMakePair(type_code, 0)));
        }
    }
    else if(granularity == 1)
    {
        for(unsigned int i = 0; i < controller->GetZoneCount(); i++)
        {
            if(!IsItemInScene(controller, granularity, (int)i))
            {
                combo->addItem(QString::fromStdString(controller->GetZoneName(i)),
                               QVariant::fromValue(qMakePair(type_code, (int)i)));
            }
        }
    }
    else if(granularity == 2)
    {
        for(unsigned int i = 0; i < controller->GetLEDCount(); i++)
        {
            if(!IsAssignableControllerLed(controller, i))
            {
                continue;
            }
            if(!IsItemInScene(controller, granularity, (int)i))
            {
                combo->addItem(QString::fromStdString(controller->GetLEDName(i)),
                               QVariant::fromValue(qMakePair(type_code, (int)i)));
            }
        }
    }
}

/** A device on its way into the scene, in the colour the next one gets. */
static std::unique_ptr<ControllerTransform> NewPlacedDevice(size_t devices_in_scene)
{
    std::unique_ptr<ControllerTransform> device = std::make_unique<ControllerTransform>();
    device->transform.position = {-5.0f, 0.0f, -5.0f};
    device->transform.scale = {1.0f, 1.0f, 1.0f};
    const QColor color = QColor::fromHsv((int)(devices_in_scene * 137 % 360), 200, 255);
    device->display_color = ToRGBColor(color.red(), color.green(), color.blue());
    return device;
}

void OpenRGB3DSpatialTab::PlaceDevice(std::unique_ptr<ControllerTransform> device)
{
    RegenerateLEDPositions(*device);
    controller_transforms.push_back(std::move(device));
    const SceneObject placed{SceneObjectKind::Device, (int)controller_transforms.size() - 1};
    const QString name = SceneEntryText(placed);
    scene_controllers_.append(name);
    EnsureControllerLinkedReferencePoint(placed.index, name);
    selected_object_ = placed;
    RefreshMappedLightsAnchor();
    SceneListChanged();
}

bool OpenRGB3DSpatialTab::AddCustomControllerToScene(int virtual_controller_index)
{
    if(virtual_controller_index < 0 || virtual_controller_index >= (int)virtual_controllers.size())
    {
        return false;
    }
    std::unique_ptr<ControllerTransform> device = NewPlacedDevice(controller_transforms.size());
    device->virtual_controller = virtual_controllers[(size_t)virtual_controller_index].get();
    device->granularity = -1;
    device->item_idx = -1;
    PlaceDevice(std::move(device));
    return true;
}

void OpenRGB3DSpatialTab::EnsureControllerLinkedReferencePoint(int transform_index, const QString& base_name)
{
    const SceneObject device{SceneObjectKind::Device, transform_index};
    if(ReferencePointOf(device) < 0)
    {
        controller_transforms[(size_t)transform_index]->linked_reference_point_index =
            AddReferencePoint(base_name.toStdString() + " Reference", REF_POINT_CUSTOM, 0x00A0FF);
        UpdateReferencePointsList();
    }
    SyncControllerLinkedReferencePoint(transform_index);
    SetInView(device, true);
}

void OpenRGB3DSpatialTab::SyncControllerLinkedReferencePoint(int transform_index)
{
    const int ref_index = ReferencePointOf({SceneObjectKind::Device, transform_index});
    if(ref_index >= 0)
    {
        ControllerTransform* transform = controller_transforms[(size_t)transform_index].get();
        ControllerLayout3D::UpdateWorldPositions(transform);
        reference_points[(size_t)ref_index]->SetPosition(ControllerLayout3D::GetControllerCenterWorld(transform));
    }
}

void OpenRGB3DSpatialTab::availableCardAdd(SpatialControllerEntryKey key, int granularity, int item_index)
{
    float x_mm = 0.0f;
    float y_mm = 0.0f;
    float z_mm = 0.0f;
    if(key.first >= 0)
    {
        GetSuggestedSpacingForAvailableRgb(key.first, x_mm, y_mm, z_mm);
    }
    AddControllerEntryToScene(key.first, granularity, key.first >= 0 ? item_index : key.second, x_mm, y_mm, z_mm);
}

void OpenRGB3DSpatialTab::AddControllerEntryToScene(int  ctrl_idx,
                                                    int  granularity,
                                                    int  item_row,
                                                    float spacing_x_mm,
                                                    float spacing_y_mm,
                                                    float spacing_z_mm)
{
    switch(ctrl_idx)
    {
        case EntryCustomController:
            AddCustomControllerToScene(item_row);
            return;
        case EntryReferencePoint:
            ShowInScene({SceneObjectKind::ReferencePoint, item_row});
            return;
        case EntryDisplayPlane:
            ShowInScene({SceneObjectKind::DisplayPlane, FindDisplayPlaneIndexById(item_row)});
            return;
        case EntrySceneProp:
            ShowInScene({SceneObjectKind::SceneProp, FindScenePropIndexById(item_row)});
            return;
        default:
            break;
    }

    const std::vector<RGBControllerInterface*> controllers = resource_manager->GetRGBControllers();
    if(ctrl_idx < 0 || ctrl_idx >= (int)controllers.size())
    {
        return;
    }
    RGBControllerInterface* controller = controllers[(size_t)ctrl_idx];
    const int part_count = granularity == 1 ? (int)controller->GetZoneCount()
                         : granularity == 2 ? (int)controller->GetLEDCount() : 1;
    if(item_row < 0 || item_row >= part_count)
    {
        return;
    }

    std::unique_ptr<ControllerTransform> device = NewPlacedDevice(controller_transforms.size());
    device->controller = controller;
    device->led_spacing_mm_x = spacing_x_mm;
    device->led_spacing_mm_y = spacing_y_mm;
    device->led_spacing_mm_z = spacing_z_mm;
    device->granularity = granularity;
    device->item_idx = item_row;
    PlaceDevice(std::move(device));
}

int OpenRGB3DSpatialTab::FindDisplayPlaneIndexById(int plane_id) const
{
    for(size_t i = 0; i < display_planes.size(); i++)
    {
        if(display_planes[i]->GetId() == plane_id)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int OpenRGB3DSpatialTab::FindScenePropIndexById(int prop_id) const
{
    for(size_t i = 0; i < scene_props_.size(); i++)
    {
        if(scene_props_[i]->GetId() == prop_id)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

SpatialControllerEntryKey OpenRGB3DSpatialTab::sceneControllerRowKey(int row) const
{
    if(row < 0 || row >= scene_controllers_.count())
    {
        return {};
    }
    if(scene_controllers_.hasKey(row))
    {
        return scene_controllers_.keyAt(row);
    }
    return SpatialControllerEntryKey(0, row);
}

