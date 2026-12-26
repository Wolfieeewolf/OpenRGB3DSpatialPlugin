// SPDX-License-Identifier: GPL-2.0-or-later

#include "OpenRGB3DSpatialTab.h"
#include "SceneProp3D.h"
#include "SpatialTabLedHelpers.h"
#include "ControllerLayout3D.h"
#include "DisplayPlaneManager.h"
#include "ZoneGrid3D.h"
#include "PluginLog.h"
#include "TransformJson.h"
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QSignalBlocker>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <unordered_set>

static constexpr int kLayoutVersion = 7;

std::string OpenRGB3DSpatialTab::ValidateLayoutDocument(const nlohmann::json& j)
{
    if(!j.is_object())
    {
        return "layout root must be a JSON object";
    }
    if(j.value("format", std::string()) != "OpenRGB3DSpatialLayout")
    {
        return "layout format must be OpenRGB3DSpatialLayout";
    }
    if(!j.contains("version") || j["version"] != kLayoutVersion)
    {
        return "layout version must be " + std::to_string(kLayoutVersion);
    }
    for(const char* section : {"grid", "room", "controllers", "reference_points", "display_planes", "zones"})
    {
        if(!j.contains(section))
        {
            return std::string("layout missing section: ") + section;
        }
    }

    const nlohmann::json& grid = j["grid"];
    if(!grid.is_object() || !grid.contains("scale_mm") || !grid["scale_mm"].is_number()
    || std::fabs(grid["scale_mm"].get<float>() - kWorldUnitMm) > 1e-4f)
    {
        return "layout grid.scale_mm must be 10 (rooms from before v0.4.0 can't be opened)";
    }
    return {};
}

/* A custom controller in a layout file: its name with this in front, at this location. */
static constexpr const char* kCustomNameTag = "[Custom] ";
static constexpr const char* kCustomLocation = "VIRTUAL_CONTROLLER";

/** OpenRGB's own rule (RGBController::CompareControllers): the path of a USB device and the bus
    number of an SMBus one change between runs. */
static bool SameLocation(const std::string& saved, const std::string& live)
{
    if(saved.rfind("HID: ", 0) == 0)
    {
        return live.rfind("HID: ", 0) == 0;
    }
    const std::size_t address = saved.rfind(", ");
    if(saved.rfind("I2C: ", 0) == 0 && address != std::string::npos)
    {
        return live.find(saved.substr(address + 2)) != std::string::npos;
    }
    return saved == live;
}

/** Whether two parts of one device (whole, a zone or an LED) share lights. */
static bool PartsOverlap(RGBControllerInterface* controller, const ControllerTransform& a, const ControllerTransform& b)
{
    if(a.granularity == b.granularity || a.granularity <= 0 || b.granularity <= 0)
    {
        return a.granularity <= 0 || b.granularity <= 0 || a.item_idx == b.item_idx;
    }
    const ControllerTransform& zone = a.granularity == 1 ? a : b;
    const ControllerTransform& led  = a.granularity == 1 ? b : a;
    if(zone.item_idx < 0 || zone.item_idx >= (int)controller->GetZoneCount())
    {
        return false;
    }
    const int first = (int)controller->GetZoneStartIndex((unsigned int)zone.item_idx);
    return led.item_idx >= first && led.item_idx < first + (int)controller->GetLEDsInZone((unsigned int)zone.item_idx);
}

static void RememberIdentity(ControllerTransform& device)
{
    device.saved_name = device.controller->GetName();
    device.saved_display_name = device.controller->GetDisplayName();
    device.saved_location = device.controller->GetLocation();
}

static nlohmann::json PlacedDeviceToJson(const ControllerTransform& device)
{
    nlohmann::json json;
    if(device.virtual_controller || device.saved_custom)
    {
        json["type"] = "virtual";
        json["name"] = kCustomNameTag + (device.virtual_controller ? device.virtual_controller->GetName() : device.saved_name);
        json["location"] = kCustomLocation;
    }
    else
    {
        const bool here = device.controller != nullptr;
        json["type"] = "physical";
        json["name"] = here ? device.controller->GetName() : device.saved_name;
        json["display_name"] = here ? device.controller->GetDisplayName() : device.saved_display_name;
        json["location"] = here ? device.controller->GetLocation() : device.saved_location;
    }
    TransformJson::WriteTransform(json, device.transform);
    json["led_spacing_mm"] = {{"x", device.led_spacing_mm_x}, {"y", device.led_spacing_mm_y}, {"z", device.led_spacing_mm_z}};
    json["granularity"] = device.granularity;
    json["item_idx"] = device.item_idx;
    json["linked_reference_point_index"] = device.linked_reference_point_index;
    json["display_color"] = device.display_color;
    if(device.light_output_lm > 0.0f)
    {
        json["light_output_lm"] = device.light_output_lm;
    }
    return json;
}

/** Not connected to anything yet. */
static std::unique_ptr<ControllerTransform> PlacedDeviceFromJson(const nlohmann::json& json)
{
    std::unique_ptr<ControllerTransform> device = std::make_unique<ControllerTransform>();
    device->saved_name = json["name"].get<std::string>();
    device->saved_display_name = json.value("display_name", std::string());
    device->saved_location = json["location"].get<std::string>();
    device->saved_custom = json["type"].get<std::string>() == "virtual";
    if(device->saved_custom && device->saved_name.rfind(kCustomNameTag, 0) == 0)
    {
        device->saved_name.erase(0, std::strlen(kCustomNameTag));
    }
    const nlohmann::json& spacing = json["led_spacing_mm"];
    device->led_spacing_mm_x = spacing["x"].get<float>();
    device->led_spacing_mm_y = spacing["y"].get<float>();
    device->led_spacing_mm_z = spacing["z"].get<float>();
    device->granularity = json["granularity"].get<int>();
    device->item_idx = json["item_idx"].get<int>();
    TransformJson::ReadTransform(json, device->transform);
    device->display_color = json["display_color"].get<unsigned int>();
    device->light_output_lm = std::max(0.0f, json.value("light_output_lm", 0.0f));
    device->linked_reference_point_index = json.value("linked_reference_point_index", -1);
    return device;
}

nlohmann::json OpenRGB3DSpatialTab::BuildLayoutJson() const
{
    nlohmann::json layout_json;

    layout_json["format"] = "OpenRGB3DSpatialLayout";
    layout_json["version"] = kLayoutVersion;

    layout_json["grid"]["snap_enabled"] = viewport->IsGridSnapEnabled();
    layout_json["grid"]["rotate_snap_enabled"] = viewport->IsRotateSnapEnabled();
    layout_json["grid"]["scale_mm"] = kWorldUnitMm;
    layout_json["grid"]["line_spacing_mm"] = grid_line_mm;

    layout_json["room"]["width"] = manual_room_width;
    layout_json["room"]["depth"] = manual_room_depth;
    layout_json["room"]["height"] = manual_room_height;

    layout_json["controllers"] = nlohmann::json::array();
    for(const std::unique_ptr<ControllerTransform>& device : controller_transforms)
    {
        layout_json["controllers"].push_back(PlacedDeviceToJson(*device));
    }

    layout_json["reference_points"] = nlohmann::json::array();
    for(const std::unique_ptr<VirtualReferencePoint3D>& point : reference_points)
    {
        layout_json["reference_points"].push_back(point->ToJson());
    }

    layout_json["display_planes"] = nlohmann::json::array();
    for(const std::unique_ptr<DisplayPlane3D>& plane : display_planes)
    {
        layout_json["display_planes"].push_back(plane->ToJson());
    }

    layout_json["scene_props"] = nlohmann::json::array();
    for(const std::unique_ptr<SceneProp3D>& prop : scene_props_)
    {
        layout_json["scene_props"].push_back(prop->ToJson());
    }

    layout_json["zones"] = zone_manager->ToJSON();
    return layout_json;
}

void OpenRGB3DSpatialTab::LoadLayoutFromJSON(const nlohmann::json& layout_json)
{
    const std::string layout_error = ValidateLayoutDocument(layout_json);
    if(!layout_error.empty())
    {
        throw std::runtime_error(layout_error);
    }

    const nlohmann::json& grid_json = layout_json["grid"];
    const bool grid_snap_enabled = grid_json["snap_enabled"].get<bool>();
    gridSnapCheckbox()->setChecked(grid_snap_enabled);
    viewport->SetGridSnapEnabled(grid_snap_enabled);

    const bool rotate_snap_enabled = grid_json.value("rotate_snap_enabled", false);
    rotateSnapCheckbox()->setChecked(rotate_snap_enabled);
    viewport->SetRotateSnapEnabled(rotate_snap_enabled);

    grid_line_mm = std::max(0.1f, grid_json.value("line_spacing_mm", kWorldUnitMm));
    viewport->SetGridLineSpacingMM(grid_line_mm);
    {
        const QSignalBlocker block(gridScaleSpin());
        gridScaleSpin()->setValue(grid_line_mm);
    }

    const nlohmann::json& room_json = layout_json["room"];
    auto show_size = [&room_json](const char* key, float& size, QDoubleSpinBox* spin) {
        size = std::clamp(room_json[key].get<float>(), kSavedRoomMinMm, kSavedRoomMaxMm);
        const QSignalBlocker block(spin);
        spin->setMaximum(std::max((double)kRoomMaxMm, (double)size));   /* one bigger than the usual 10 m keeps its size */
        spin->setValue(size);
    };
    show_size("width", manual_room_width, roomWidthSpin());
    show_size("depth", manual_room_depth, roomDepthSpin());
    show_size("height", manual_room_height, roomHeightSpin());

    viewport->SetRoomDimensions(manual_room_width, manual_room_depth, manual_room_height);

    /* Everything in it is made again below; layers and zones keep what they aim at. */
    SelectSceneObject({});
    viewport->ClearSelection();
    controller_transforms.clear();
    display_planes.clear();
    scene_props_.clear();
    reference_points.clear();
    scene_controllers_.clear();

    for(const nlohmann::json& device_json : layout_json["controllers"])
    {
        controller_transforms.push_back(PlacedDeviceFromJson(device_json));
        scene_controllers_.append(QString());   /* its text: SceneListChanged */
    }
    for(const nlohmann::json& point_json : layout_json["reference_points"])
    {
        if(std::unique_ptr<VirtualReferencePoint3D> point = VirtualReferencePoint3D::FromJson(point_json))
        {
            reference_points.push_back(std::move(point));
        }
    }

    const int saved_points = (int)reference_points.size();
    for(const std::unique_ptr<ControllerTransform>& device : controller_transforms)
    {
        if(device->linked_reference_point_index >= saved_points)
        {
            device->linked_reference_point_index = -1;
        }
    }
    for(const nlohmann::json& plane_json : layout_json["display_planes"])
    {
        if(std::unique_ptr<DisplayPlane3D> plane = DisplayPlane3D::FromJson(plane_json))
        {
            if(plane->GetReferencePointIndex() >= saved_points)
            {
                plane->SetReferencePointIndex(-1);
            }
            display_planes.push_back(std::move(plane));
        }
    }

    if(layout_json.contains("scene_props"))
    {
        for(const nlohmann::json& prop_json : layout_json["scene_props"])
        {
            if(std::unique_ptr<SceneProp3D> prop = SceneProp3D::FromJson(prop_json))
            {
                if(prop->GetReferencePointIndex() >= saved_points)
                {
                    prop->SetReferencePointIndex(-1);
                }
                scene_props_.push_back(std::move(prop));
            }
        }
    }

    viewport->SetControllerTransforms(&controller_transforms);
    ConnectWaitingDevices();
    for(int i = 0; i < (int)controller_transforms.size(); i++)
    {
        EnsureControllerLinkedReferencePoint(i, SceneEntryText({SceneObjectKind::Device, i}));
    }

    std::vector<SceneObject> objects;
    for(int i = 0; i < (int)display_planes.size(); i++)
    {
        objects.push_back({SceneObjectKind::DisplayPlane, i});
    }
    for(int i = 0; i < (int)scene_props_.size(); i++)
    {
        objects.push_back({SceneObjectKind::SceneProp, i});
    }
    for(int i = 0; i < (int)reference_points.size(); i++)
    {
        if(OwnerOfReferencePoint(i).kind == SceneObjectKind::None)
        {
            objects.push_back({SceneObjectKind::ReferencePoint, i});
        }
    }
    for(const SceneObject& object : objects)
    {
        if(IsInView(object))
        {
            SetInView(object, true);   /* its reference point too */
            SyncReferencePointOf(object);
            scene_controllers_.append(SceneEntryText(object), SceneEntryKey(object));
        }
    }

    UpdateDisplayPlanesList();
    UpdateScenePropsList();
    UpdateReferencePointsList();
    NotifyDisplayPlaneChanged();
    NotifyScenePropChanged();

    zone_manager->FromJSON(layout_json["zones"]);

    viewport->SetReferencePoints(&reference_points);
    RebindCustomControllerDeviceMappings();
    RefreshMappedLightsAnchor();
    SceneListChanged();
    viewport->ResetCameraToDefault();
    ClearLayoutDirty();
}

void OpenRGB3DSpatialTab::LetGoOfLostDevices()
{
    const std::vector<RGBControllerInterface*> live = resource_manager->GetRGBControllers();
    bool lost_any = false;
    for(const std::unique_ptr<ControllerTransform>& device : controller_transforms)
    {
        if(!device->controller)
        {
            continue;
        }
        /* A new device can sit where a deleted one was in memory: the names must be the same too. */
        if(std::find(live.begin(), live.end(), device->controller) != live.end()
           && device->controller->GetName() == device->saved_name
           && device->controller->GetLocation() == device->saved_location)
        {
            RememberIdentity(*device);   /* it may have been renamed in OpenRGB */
            continue;
        }
        device->controller = nullptr;
        RegenerateLEDPositions(*device);
        lost_any = true;
    }
    if(lost_any)
    {
        const bool unsaved = layout_dirty;
        SceneListChanged();
        SetLayoutDirty(unsaved);
    }
}

void OpenRGB3DSpatialTab::ConnectWaitingDevices()
{
    const std::vector<RGBControllerInterface*> live = resource_manager->GetRGBControllers();
    auto connect_device = [&](ControllerTransform& device, bool exact) {
        for(RGBControllerInterface* controller : live)
        {
            const bool same = exact ? controller->GetName() == device.saved_name
                                          && controller->GetLocation() == device.saved_location
                                    : (controller->GetName() == device.saved_name
                                       || (!device.saved_display_name.empty()
                                           && controller->GetDisplayName() == device.saved_display_name))
                                          && SameLocation(device.saved_location, controller->GetLocation());
            if(!same || std::any_of(controller_transforms.begin(), controller_transforms.end(),
                                    [&](const std::unique_ptr<ControllerTransform>& other) {
                                        return other->controller == controller && PartsOverlap(controller, *other, device);
                                    }))
            {
                continue;
            }
            /* Every part of one device has the same LED spacing. */
            TryGetCanonicalPhysicalSpacing(controller_transforms, controller, device.led_spacing_mm_x,
                                           device.led_spacing_mm_y, device.led_spacing_mm_z);
            device.controller = controller;
            return true;
        }
        return false;
    };

    std::vector<ControllerTransform*> found;
    for(const bool exact : {true, false})
    {
        for(const std::unique_ptr<ControllerTransform>& device : controller_transforms)
        {
            if(!device->IsWaiting())
            {
                continue;
            }
            if(device->saved_custom)
            {
                const int index = FindCustomController(device->saved_name, -1);
                device->virtual_controller = index >= 0 ? virtual_controllers[(size_t)index].get() : nullptr;
            }
            else
            {
                connect_device(*device, exact);
            }
            if(!device->IsWaiting())
            {
                found.push_back(device.get());
            }
        }
    }
    if(found.empty())
    {
        return;
    }
    for(ControllerTransform* device : found)
    {
        RegenerateLEDPositions(*device);
    }

    if(effect_running)
    {
        SetControllersToCustomMode();
    }
    const bool unsaved = layout_dirty;
    RefreshMappedLightsAnchor();
    SceneListChanged();
    SetLayoutDirty(unsaved);
}

void OpenRGB3DSpatialTab::RegenerateLEDPositions(ControllerTransform& device)
{
    device.led_positions.clear();
    if(device.virtual_controller)
    {
        device.led_spacing_mm_x = device.virtual_controller->GetSpacingX();
        device.led_spacing_mm_y = device.virtual_controller->GetSpacingY();
        device.led_spacing_mm_z = device.virtual_controller->GetSpacingZ();
        device.led_positions = device.virtual_controller->GenerateLEDPositions(kWorldUnitMm);
    }
    else if(device.controller)
    {
        RememberIdentity(device);
        for(const LEDPosition3D& led : ControllerLayout3D::GenerateCustomGridLayoutWithSpacing(
                device.controller, device.led_spacing_mm_x, device.led_spacing_mm_y, device.led_spacing_mm_z, kWorldUnitMm))
        {
            unsigned int index = 0;
            if(device.granularity <= 0 || (device.granularity == 1 && (int)led.zone_idx == device.item_idx)
               || (device.granularity == 2
                   && TryGetObjectCreatorGlobalLedIndex(device.controller, led.zone_idx, led.led_idx, &index)
                   && (int)index == device.item_idx))
            {
                device.led_positions.push_back(led);
            }
        }
    }
    ControllerLayout3D::MarkWorldPositionsDirty(&device);
    ControllerLayout3D::UpdateWorldPositions(&device);
}

void OpenRGB3DSpatialTab::RefreshHiddenControllerStates()
{
    const std::unordered_set<RGBControllerInterface*> under_virtuals = ControllersUnderVirtuals(controller_transforms);
    for(const std::unique_ptr<ControllerTransform>& device : controller_transforms)
    {
        device->hidden_by_virtual = device->controller && under_virtuals.count(device->controller) > 0;
    }
}
