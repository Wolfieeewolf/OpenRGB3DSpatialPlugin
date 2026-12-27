// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionEditorDialog.h"
#include "ActionApplier.h"
#include "ActionCatalog.h"
#include "ActionEditorControllerNames.h"
#include "ActionMedia.h"
#include "ActionScript.h"
#include "ActionTimelineWidget.h"
#include "DeviceLedSender.h"
#include "LEDPosition3D.h"
#include "OpenRGB3DSpatialTab.h"
#include "ZoneManager3D.h"

#include <QComboBox>
#include <QLabel>

#include <algorithm>
#include <climits>
#include <cmath>
#include <utility>
#include <vector>

/** Most LED rows under one zone. */
static constexpr size_t kMaxLedRows = 256;

/** The name clips find the zone by: OpenRGB's own, whatever the user calls it. */
static std::string ZoneKey(RGBControllerInterface* controller, unsigned int zone)
{
    std::string name = controller->GetZoneName(zone);
    if(name.empty())
    {
        name = controller->GetZoneDisplayName(zone);
    }
    return name.empty() ? "Zone " + std::to_string(zone) : name;
}

static QString ZoneLabel(RGBControllerInterface* controller, unsigned int zone)
{
    const std::string name = controller->GetZoneDisplayName(zone);
    return QString::fromStdString(name.empty() ? ZoneKey(controller, zone) : name);
}

namespace
{
/** One zone's LEDs in a device or a custom controller. */
struct ZoneLeds
{
    RGBControllerInterface* controller = nullptr;
    unsigned int            zone       = 0;
    std::string             key;
    std::vector<int>          led_indices; /* in the whole device */
    std::vector<unsigned int> led_numbers; /* in the zone */
};
}

/** The zones a device's lights are in, in the order the lights come. */
static std::vector<ZoneLeds> ZonesOf(const ControllerTransform& transform)
{
    std::vector<ZoneLeds> zones;
    for(const LEDPosition3D& led : transform.led_positions)
    {
        RGBControllerInterface* controller = led.controller ? led.controller : transform.controller;
        if(!controller || led.zone_idx >= controller->GetZoneCount()
           || led.led_idx >= controller->GetLEDsInZone(led.zone_idx))
        {
            continue;
        }
        std::vector<ZoneLeds>::iterator zone = std::find_if(zones.begin(), zones.end(), [&](const ZoneLeds& z) {
            return z.controller == controller && z.zone == led.zone_idx;
        });
        if(zone == zones.end())
        {
            zones.push_back({controller, led.zone_idx, ZoneKey(controller, led.zone_idx), {}, {}});
            zone = zones.end() - 1;
        }
        const int index = (int)(controller->GetZoneStartIndex(led.zone_idx) + led.led_idx);
        if(std::find(zone->led_indices.begin(), zone->led_indices.end(), index) == zone->led_indices.end())
        {
            zone->led_indices.push_back(index);
            zone->led_numbers.push_back(led.led_idx);
        }
    }
    return zones;
}

/** A device's row with its zones and LEDs below it. One that isn't connected has only its own row. */
ActionTimelineWidget::Node ActionEditorDialog::buildControllerNode(const ControllerTransform& transform) const
{
    const std::string key = ControllerKeyName(transform);
    ActionTimelineWidget::Node device;
    device.label = QString::fromStdString(key);
    device.target.kind = Action::TargetKind::Device;
    device.target.device_name = key;
    if(DeviceLedSender::IsPaused())
    {
        return device; /* OpenRGB is replacing its devices */
    }

    int leds = 0;
    const std::vector<ZoneLeds> zones = ZonesOf(transform);
    for(const ZoneLeds& zone : zones)
    {
        ActionTimelineWidget::Node row;
        row.label = ZoneLabel(zone.controller, zone.zone);
        if(std::count_if(zones.begin(), zones.end(), [&](const ZoneLeds& other) { return other.key == zone.key; }) > 1)
        {
            const std::string display = zone.controller->GetDisplayName();
            row.label += QStringLiteral(" \u00b7 ")
                       + QString::fromStdString(display.empty() ? zone.controller->GetName() : display);
        }
        row.target.kind = Action::TargetKind::Zone;
        row.target.device_name = key;
        row.target.zone_name = zone.key;
        row.led_count = (int)zone.led_indices.size();
        leds += row.led_count;
        for(size_t i = 0; i < std::min(zone.led_indices.size(), kMaxLedRows); ++i)
        {
            ActionTimelineWidget::Node led;
            led.label = QStringLiteral("LED %1").arg(zone.led_numbers[i]);
            led.target = row.target;
            led.target.kind = Action::TargetKind::Leds;
            led.target.led_indices = {zone.led_indices[i]};
            led.led_count = row.led_count;
            row.children.push_back(std::move(led));
        }
        device.children.push_back(std::move(row));
    }
    device.led_count = std::max(1, leds);
    return device;
}

/** The ones of these devices that are in the pack, in its order (the one Sequence space plays in). */
std::vector<int> ActionEditorDialog::packDevicesInOrder(const std::vector<int>& devices) const
{
    std::vector<std::pair<int, int>> ranked;
    for(int device : devices)
    {
        const std::string key = deviceKey(device);
        if(!tab_->GetControllerTransforms()[(size_t)device]->hidden_by_virtual && deviceSelectedForPack(key))
        {
            const std::vector<std::string>::const_iterator at = std::find(pack_.devices.begin(), pack_.devices.end(), key);
            ranked.push_back({at == pack_.devices.end() ? INT_MAX : (int)(at - pack_.devices.begin()), device});
        }
    }
    std::stable_sort(ranked.begin(), ranked.end(),
                     [](const std::pair<int, int>& a, const std::pair<int, int>& b) { return a.first < b.first; });
    std::vector<int> ordered;
    for(const std::pair<int, int>& entry : ranked)
    {
        ordered.push_back(entry.second);
    }
    return ordered;
}

void ActionEditorDialog::onRebuildTimelineModel()
{
    timeline_->setScene(tab_->GetControllerTransformsMutable(), tab_->GetZoneManager(), tab_->ActionRoomContext());

    const std::vector<std::unique_ptr<ControllerTransform>>& transforms = tab_->GetControllerTransforms();
    QVector<ActionTimelineWidget::Node> devices;
    std::vector<bool> in_a_zone(transforms.size(), false);
    int pack_leds = 0;
    auto device_node = [&](int index, const QString& scene_zone) {
        ActionTimelineWidget::Node node = buildControllerNode(*transforms[(size_t)index]);
        node.transform_index = index;
        node.scene_zone_name = scene_zone;
        node.reorderable = true;
        pack_leds += node.led_count;
        return node;
    };

    ZoneManager3D* zones = tab_->GetZoneManager();
    for(int i = 0; i < zones->GetZoneCount(); ++i)
    {
        const Zone3D* zone = zones->GetZone(i);
        ActionTimelineWidget::Node zone_node;
        zone_node.label = QString::fromStdString(zone->GetName());
        zone_node.target.kind = Action::TargetKind::SceneZone;
        zone_node.target.scene_zone_name = zone->GetName();
        zone_node.expanded = true;
        zone_node.led_count = 0;
        ActionTimelineWidget::Node all_leds = zone_node;
        all_leds.label = QStringLiteral("All LEDs");
        all_leds.target.flatten_leds = true;
        all_leds.expanded = false;

        QVector<ActionTimelineWidget::Node> members;
        for(int index : packDevicesInOrder(zone->GetControllers()))
        {
            ActionTimelineWidget::Node device = device_node(index, zone_node.label);
            in_a_zone[(size_t)index] = true;
            for(const ActionTimelineWidget::Node& device_zone : device.children)
            {
                for(ActionTimelineWidget::Node led : device_zone.children)
                {
                    led.label = device.label + QStringLiteral(" \u00b7 ") + led.label;
                    led.led_count = 1;
                    all_leds.children.push_back(std::move(led));
                }
            }
            zone_node.led_count += device.led_count;
            members.push_back(std::move(device));
        }
        if(members.isEmpty())
        {
            continue;
        }
        if(!all_leds.children.isEmpty())
        {
            all_leds.led_count = zone_node.led_count;
            zone_node.children.push_back(std::move(all_leds));
        }
        zone_node.children += members;
        devices.push_back(std::move(zone_node));
    }

    std::vector<int> loose;
    for(size_t i = 0; i < transforms.size(); ++i)
    {
        if(!in_a_zone[i])
        {
            loose.push_back((int)i);
        }
    }
    for(int index : packDevicesInOrder(loose))
    {
        devices.push_back(device_node(index, QString()));
    }

    /* Room FX: one row over the whole show, painted after every other row. */
    ActionTimelineWidget::Node room_fx;
    room_fx.label = QStringLiteral("Room FX (over everything)");
    room_fx.target.kind = Action::TargetKind::All;
    room_fx.target.room_fx = true;
    room_fx.led_count = std::max(1, pack_leds);
    ActionTimelineWidget::Node all;
    all.label = QStringLiteral("All (this pack)");
    all.target.kind = Action::TargetKind::All;
    all.led_count = room_fx.led_count;
    devices.prepend(std::move(all));
    devices.prepend(std::move(room_fx));
    timeline_->setModel(std::move(devices));
}

/** `controller_indices`: the devices of one scene zone (or those in none) in their new order. */
void ActionEditorDialog::onSceneZoneControllersReordered(const QString& scene_zone_name,
                                                         const QVector<int>& controller_indices)
{
    if(Zone3D* zone = scene_zone_name.isEmpty() ? nullptr
                                                : tab_->GetZoneManager()->GetZoneByName(scene_zone_name.toStdString()))
    {
        /* The zone's devices that aren't in this pack keep their places. */
        std::vector<int> order = zone->GetControllers();
        int next = 0;
        for(int& device : order)
        {
            if(controller_indices.contains(device))
            {
                device = controller_indices[next++];
            }
        }
        zone->SetControllers(std::move(order));
        tab_->SetLayoutDirty();
    }

    if(pack_.devices.empty())
    {
        for(int device : sceneDevices())
        {
            pack_.devices.push_back(deviceKey(device));
        }
    }
    std::vector<std::string> group;
    for(int device : controller_indices)
    {
        group.push_back(deviceKey(device));
    }
    std::vector<size_t> slots_of_group;
    for(size_t i = 0; i < pack_.devices.size(); ++i)
    {
        if(std::any_of(group.begin(), group.end(),
                       [&](const std::string& name) { return ControllerNamesMatch(pack_.devices[i], name); }))
        {
            slots_of_group.push_back(i);
        }
    }
    if(slots_of_group.size() == group.size())
    {
        for(size_t i = 0; i < group.size(); ++i)
        {
            pack_.devices[slots_of_group[i]] = group[i];
        }
    }

    onRebuildTimelineModel();
    packEdited();
    status_label_->setText(scene_zone_name.isEmpty()
        ? QStringLiteral("Controller order updated for Sequence space.")
        : QStringLiteral("Reordered controllers in \u201c%1\u201d (Sequence space uses this order)").arg(scene_zone_name));
}

int ActionEditorDialog::ensureTrackForTarget(const Action::Target& target, const QString& label)
{
    for(size_t i = 0; i < pack_.tracks.size(); ++i)
    {
        if(Action::TargetEquals(pack_.tracks[i].target, target))
        {
            return (int)i;
        }
    }
    Action::Track track;
    track.name = label.toStdString();
    track.target = target;
    pack_.tracks.push_back(std::move(track));
    return (int)pack_.tracks.size() - 1;
}

void ActionEditorDialog::addClipAt(int row_index, int ms, const QString& effect_id)
{
    applyFormToSelectedClip();
    timeline_->cancelDrag();
    row_index = std::clamp(row_index, 0, (int)timeline_->rows().size() - 1);
    const ActionTimelineWidget::Row& row = timeline_->rows()[row_index];

    Action::Clip clip;
    clip.effect_id = effect_id.toStdString();
    clip.start_ms = std::clamp(ms, 0, pack_.duration_ms - 1);
    ActionCatalog::Entry entry;
    for(const ActionCatalog::Entry& known : ActionCatalog::LoadEntries(toolbox_dir_))
    {
        entry = known.id == effect_id ? known : entry;
    }
    clip.end_ms = std::min(pack_.duration_ms, clip.start_ms + (int)std::lround(entry.seconds * 1000.0));
    ActionCatalog::SetStartColors(&clip, entry);
    clip.period_ms = 800;
    if(Action::IsMediaEffect(clip.effect_id))
    {
        clip.play_bounds = Action::PlayBounds::TrackLights;
        clip.period_ms = 2000;
        if(clip.effect_id == "media_text")
        {
            clip.media_scroll = true;
            clip.media_text = "Hello";
            clip.direction = Action::Direction::Left;
        }
    }
    else
    {
        clip.play_bounds = Action::DefaultPlayBoundsFor(row.target);
        clip.axis_space = Action::TargetIsMultiDeviceGroup(row.target) ? Action::AxisSpace::Room : Action::AxisSpace::Device;
        if(entry.towards_room)
        {
            clip.axis_space = Action::AxisSpace::Room;
            clip.direction = entry.towards;
        }
    }
    const QString preset = gradient_preset_->currentData().toString();
    if(!preset.isEmpty())
    {
        applyGradientPreset(&clip, preset);
    }

    /* Layer lanes: the lane under the pointer when free, otherwise the first free lane, or a
       new lane on top, so a drop over a playing effect layers with it instead of hiding it. */
    const int track_index = ensureTrackForTarget(row.target, row.label);
    Action::Track& track = pack_.tracks[(size_t)track_index];
    const bool own_row = timeline_->trackIndexForRow(row_index) == track_index;
    const int lanes_before = Action::TrackLayerCount(track);
    clip.layer = Action::ChooseClipLayer(track, clip.start_ms, clip.end_ms,
                                         own_row ? timeline_->laneHint() : lanes_before - 1);
    if(clip.layer >= lanes_before && !track.clips.empty())
    {
        track.layers_open = true; /* so each effect shows in its own lane */
    }
    track.clips.push_back(clip);

    selected_track_ = track_index;
    selected_clip_ = (int)track.clips.size() - 1;
    timeline_->setSelectedClip(selected_track_, selected_clip_);
    clipEdited();
    applyClipToForm();

    const QString where = clip.play_bounds == Action::PlayBounds::RoomBox ? QStringLiteral("Play on whole room")
                        : row.target.kind == Action::TargetKind::SceneZone
                            ? QStringLiteral("Play on this zone, centred on it")
                            : QStringLiteral("Play on this track's lights");
    status_label_->setText(QStringLiteral("Added %1 \u2014 %2").arg(props_hint_->text(), where));
}
