// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionEditorDialog.h"
#include "ActionCatalog.h"
#include "ActionGradientBar.h"
#include "ActionTimelineWidget.h"
#include "ActionToolBar.h"
#include "ActionApplier.h"
#include "ActionMedia.h"
#include "ActionScript.h"
#include "LEDPosition3D.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginSettingsPaths.h"
#include "PluginUiUtils.h"
#include "VirtualController3D.h"
#include "ZoneManager3D.h"
#include "EffectCollapsibleSection.h"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>

#include "ActionEditorControllerNames.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <system_error>
#include <utility>
#include <vector>


static QString ZoneLabelForLed(RGBControllerInterface* rgb, unsigned int zone_idx)
{
    if(rgb && zone_idx < rgb->GetZoneCount())
    {
        QString name = QString::fromStdString(rgb->GetZoneDisplayName(zone_idx));
        if(name.isEmpty())
        {
            name = QString::fromStdString(rgb->GetZoneName(zone_idx));
        }
        if(!name.isEmpty())
        {
            return name;
        }
    }
    return QStringLiteral("Zone %1").arg(zone_idx);
}

static bool TryGlobalLedIndex(RGBControllerInterface* rgb, unsigned int zone_idx, unsigned int led_idx, int* out)
{
    if(!rgb || !out || zone_idx >= rgb->GetZoneCount())
    {
        return false;
    }
    if(led_idx >= rgb->GetZoneLEDsCount(zone_idx))
    {
        return false;
    }
    const unsigned int global = rgb->GetZoneStartIndex(zone_idx) + led_idx;
    if(global >= rgb->GetLEDCount())
    {
        return false;
    }
    *out = (int)global;
    return true;
}


ActionTimelineWidget::Node ActionEditorDialog::buildControllerNode(ControllerTransform* transform, int index) const
{
    ActionTimelineWidget::Node ctrl;
    ctrl.label = ControllerLabel(transform, index);
    const std::string key = ControllerKeyName(transform, index);
    ctrl.target.kind = Action::TargetKind::Device;
    ctrl.target.device_name = key;

    struct ZoneBucket
    {
        QString label;
        QString zone_name;
        std::vector<int> led_globals;
        std::vector<unsigned int> led_in_zone;
    };
    std::map<std::pair<RGBControllerInterface*, unsigned int>, ZoneBucket> zones;

    for(const LEDPosition3D& led : transform->led_positions)
    {
        RGBControllerInterface* rgb = led.controller ? led.controller : transform->controller;
        const std::pair<RGBControllerInterface*, unsigned int> zone_key = std::make_pair(rgb, led.zone_idx);
        ZoneBucket& bucket = zones[zone_key];
        if(bucket.zone_name.isEmpty())
        {
            // Canonical OpenRGB zone name for matching; UI label stays display-friendly.
            if(rgb)
            {
                bucket.zone_name = QString::fromStdString(rgb->GetZoneName(led.zone_idx));
                if(bucket.zone_name.isEmpty())
                {
                    bucket.zone_name = QString::fromStdString(rgb->GetZoneDisplayName(led.zone_idx));
                }
                if(bucket.zone_name.isEmpty())
                {
                    bucket.zone_name = QStringLiteral("Zone %1").arg(led.zone_idx);
                }
                bucket.label = ZoneLabelForLed(rgb, led.zone_idx);
            }
            else
            {
                bucket.zone_name = QStringLiteral("LEDs");
                bucket.label = bucket.zone_name;
            }
        }
        int global = -1;
        if(rgb && TryGlobalLedIndex(rgb, led.zone_idx, led.led_idx, &global))
        {
            if(std::find(bucket.led_globals.begin(), bucket.led_globals.end(), global) == bucket.led_globals.end())
            {
                bucket.led_globals.push_back(global);
                bucket.led_in_zone.push_back(led.led_idx);
            }
        }
        else if(std::find(bucket.led_in_zone.begin(), bucket.led_in_zone.end(), led.led_idx) == bucket.led_in_zone.end())
        {
            bucket.led_globals.push_back((int)led.led_idx);
            bucket.led_in_zone.push_back(led.led_idx);
        }
    }

    for(std::pair<const std::pair<RGBControllerInterface*, unsigned int>, ZoneBucket>& entry : zones)
    {
        ZoneBucket& bucket = entry.second;
        int same_label = 0;
        for(const std::pair<const std::pair<RGBControllerInterface*, unsigned int>, ZoneBucket>& other : zones)
        {
            if(other.second.zone_name == bucket.zone_name)
            {
                ++same_label;
            }
        }
        if(same_label > 1 && entry.first.first)
        {
            QString device = QString::fromStdString(entry.first.first->GetDisplayName());
            if(device.isEmpty())
            {
                device = QString::fromStdString(entry.first.first->GetName());
            }
            if(!device.isEmpty())
            {
                bucket.label = bucket.zone_name + QStringLiteral(" \u00b7 ") + device;
            }
        }

        ActionTimelineWidget::Node zone;
        zone.label = bucket.label;
        zone.target.kind = Action::TargetKind::Zone;
        zone.target.device_name = key;
        zone.target.zone_name = bucket.zone_name.toStdString();

        const size_t led_count = bucket.led_globals.size();
        zone.led_count = (int)std::max<size_t>(1, led_count);
        const size_t led_cap = std::min(led_count, size_t{256});
        for(size_t li = 0; li < led_cap; ++li)
        {
            ActionTimelineWidget::Node led_node;
            led_node.label = QStringLiteral("LED %1").arg(bucket.led_in_zone[li]);
            led_node.target.kind = Action::TargetKind::Leds;
            led_node.target.device_name = key;
            led_node.target.zone_name = bucket.zone_name.toStdString();
            led_node.target.led_indices = {bucket.led_globals[li]};
            led_node.led_count = zone.led_count;
            zone.children.push_back(std::move(led_node));
        }
        ctrl.children.push_back(std::move(zone));
    }
    int total_leds = 0;
    for(const ActionTimelineWidget::Node& z : ctrl.children)
    {
        total_leds += z.led_count;
    }
    ctrl.led_count = std::max(1, total_leds);
    return ctrl;
}

void ActionEditorDialog::onRebuildTimelineModel()
{
    QVector<ActionTimelineWidget::Node> roots;

    ActionTimelineWidget::Node all;
    all.label = QStringLiteral("All (this pack)");
    all.target.kind = Action::TargetKind::All;
    int pack_leds = 0;

    if(tab_)
    {
        timeline_->setControllerTransforms(tab_->GetControllerTransformsMutable());
        timeline_->setZoneManager(tab_->GetZoneManager());
        Action::ApplySpatialContext room;
        if(tab_->GetActionRoomWorldBounds(&room))
        {
            timeline_->setRoomWorldBounds(room);
        }
        const std::vector<std::unique_ptr<ControllerTransform>>& transforms = tab_->GetControllerTransforms();
        ZoneManager3D* zones = tab_->GetZoneManager();

        std::vector<bool> claimed((size_t)transforms.size(), false);

        auto append_controller = [&](int i, ActionTimelineWidget::Node* parent,
                                     const QString& scene_zone_name, bool reorderable) {
            if(i < 0 || i >= (int)transforms.size())
            {
                return;
            }
            ControllerTransform* transform = transforms[(size_t)i].get();
            if(!transform || transform->hidden_by_virtual)
            {
                return;
            }
            const std::string key = ControllerKeyName(transform, i);
            if(!deviceSelectedForPack(key))
            {
                return;
            }
            ActionTimelineWidget::Node ctrl = buildControllerNode(transform, i);
            ctrl.expanded = false;
            ctrl.transform_index = i;
            ctrl.scene_zone_name = scene_zone_name;
            ctrl.reorderable = reorderable;
            pack_leds += ctrl.led_count;
            claimed[(size_t)i] = true;
            if(parent)
            {
                parent->led_count += ctrl.led_count;
                parent->children.push_back(std::move(ctrl));
            }
            else
            {
                roots.push_back(std::move(ctrl));
            }
        };

        if(zones)
        {
            for(int zi = 0; zi < zones->GetZoneCount(); ++zi)
            {
                Zone3D* zone = zones->GetZone(zi);
                if(!zone)
                {
                    continue;
                }
                bool any = false;
                for(int ci : zone->GetControllers())
                {
                    if(ci < 0 || ci >= (int)transforms.size())
                    {
                        continue;
                    }
                    ControllerTransform* t = transforms[(size_t)ci].get();
                    if(t && !t->hidden_by_virtual && deviceSelectedForPack(ControllerKeyName(t, ci)))
                    {
                        any = true;
                        break;
                    }
                }
                if(!any)
                {
                    continue;
                }

                ActionTimelineWidget::Node zone_node;
                zone_node.label = QString::fromStdString(zone->GetName());
                zone_node.target.kind = Action::TargetKind::SceneZone;
                zone_node.target.scene_zone_name = zone->GetName();
                zone_node.expanded = true;
                zone_node.led_count = 0;

                ActionTimelineWidget::Node all_leds;
                all_leds.label = QStringLiteral("All LEDs");
                all_leds.target.kind = Action::TargetKind::SceneZone;
                all_leds.target.scene_zone_name = zone->GetName();
                all_leds.target.flatten_leds = true;
                all_leds.expanded = false;
                all_leds.led_count = 0;

                for(int ci : zone->GetControllers())
                {
                    if(ci < 0 || ci >= (int)transforms.size())
                    {
                        continue;
                    }
                    ControllerTransform* transform = transforms[(size_t)ci].get();
                    if(!transform || transform->hidden_by_virtual)
                    {
                        continue;
                    }
                    const std::string key = ControllerKeyName(transform, ci);
                    if(!deviceSelectedForPack(key))
                    {
                        continue;
                    }
                    int led_slot = 0;
                    for(const LEDPosition3D& led : transform->led_positions)
                    {
                        RGBControllerInterface* rgb = led.controller ? led.controller : transform->controller;
                        int global = -1;
                        if(!rgb || !TryGlobalLedIndex(rgb, led.zone_idx, led.led_idx, &global))
                        {
                            continue;
                        }
                        ActionTimelineWidget::Node led_node;
                        led_node.label = ControllerLabel(transform, ci)
                            + QStringLiteral(" \u00b7 LED %1").arg(led.led_idx);
                        led_node.target.kind = Action::TargetKind::Leds;
                        led_node.target.device_name = key;
                        led_node.target.zone_name = ZoneLabelForLed(rgb, led.zone_idx).toStdString();
                        led_node.target.led_indices = {global};
                        led_node.led_count = 1;
                        all_leds.children.push_back(std::move(led_node));
                        ++led_slot;
                    }
                    all_leds.led_count += led_slot;
                }
                if(all_leds.led_count > 0)
                {
                    zone_node.led_count += all_leds.led_count;
                    zone_node.children.push_back(std::move(all_leds));
                }

                std::vector<int> zone_order(zone->GetControllers().begin(), zone->GetControllers().end());
                std::stable_sort(zone_order.begin(), zone_order.end(), [&](int a, int b) {
                    auto rank = [&](int idx) {
                        if(idx < 0 || idx >= (int)transforms.size() || !transforms[(size_t)idx])
                        {
                            return 100000 + idx;
                        }
                        const std::string key = ControllerKeyName(transforms[(size_t)idx].get(), idx);
                        const std::vector<std::string>::iterator it = std::find(pack_.devices.begin(), pack_.devices.end(), key);
                        if(it == pack_.devices.end())
                        {
                            return 100000 + idx;
                        }
                        return (int)std::distance(pack_.devices.begin(), it);
                    };
                    return rank(a) < rank(b);
                });
                for(int ci : zone_order)
                {
                    append_controller(ci, &zone_node, zone_node.label, true);
                }

                if(!zone_node.children.isEmpty())
                {
                    zone_node.led_count = std::max(1, zone_node.led_count);
                    roots.push_back(std::move(zone_node));
                }
            }
        }

        ActionTimelineWidget::Node ungrouped;
        ungrouped.label = QStringLiteral("Ungrouped");
        ungrouped.target.kind = Action::TargetKind::All; // not used for painting; containers only
        ungrouped.expanded = true;
        std::vector<int> loose;
        for(int i = 0; i < (int)transforms.size(); ++i)
        {
            if(!claimed[(size_t)i])
            {
                loose.push_back(i);
            }
        }
        std::stable_sort(loose.begin(), loose.end(), [&](int a, int b) {
            auto rank = [&](int idx) {
                ControllerTransform* transform = transforms[(size_t)idx].get();
                if(!transform)
                {
                    return 100000 + idx;
                }
                const std::string key = ControllerKeyName(transform, idx);
                const std::vector<std::string>::iterator it = std::find(pack_.devices.begin(), pack_.devices.end(), key);
                if(it == pack_.devices.end())
                {
                    return 100000 + idx;
                }
                return (int)std::distance(pack_.devices.begin(), it);
            };
            return rank(a) < rank(b);
        });
        for(int i : loose)
        {
            append_controller(i, &ungrouped, QStringLiteral("__ungrouped__"), true);
        }
        if(!ungrouped.children.isEmpty())
        {
            ungrouped.target.kind = Action::TargetKind::SceneZone;
            ungrouped.target.scene_zone_name = std::string("__ungrouped__");
            for(ActionTimelineWidget::Node& child : ungrouped.children)
            {
                roots.push_back(std::move(child));
            }
        }
    }
    all.led_count = std::max(1, pack_leds);
    /* Room FX: one row over the whole show, painted after every other row. */
    ActionTimelineWidget::Node room_fx;
    room_fx.label = QStringLiteral("Room FX (over everything)");
    room_fx.target.kind = Action::TargetKind::All;
    room_fx.target.room_fx = true;
    room_fx.led_count = all.led_count;
    roots.prepend(std::move(all));
    roots.prepend(std::move(room_fx));

    timeline_->setModel(std::move(roots));
    /* Controller picks, maps and reorders change the pack too: let undo see them. */
    scheduleHistoryCommit();
}

void ActionEditorDialog::onSceneZoneControllersReordered(const QString& scene_zone_name,
                                                             const QVector<int>& controller_indices)
{
    if(!tab_ || controller_indices.isEmpty())
    {
        return;
    }

    const bool ungrouped = scene_zone_name.isEmpty()
        || scene_zone_name == QStringLiteral("__ungrouped__");

    // Persist order into the scene zone when one is named (keeps non-pack members).
    if(!ungrouped)
    {
        ZoneManager3D* zones = tab_->GetZoneManager();
        Zone3D* zone = zones ? zones->GetZoneByName(scene_zone_name.toStdString()) : nullptr;
        if(zone)
        {
            const std::vector<int>& full = zone->GetControllers();
            std::vector<int> result;
            result.reserve(full.size());
            bool spliced = false;
            for(int idx : full)
            {
                const bool in_order = controller_indices.contains(idx);
                if(in_order)
                {
                    if(!spliced)
                    {
                        for(int n : controller_indices)
                        {
                            result.push_back(n);
                        }
                        spliced = true;
                    }
                }
                else
                {
                    result.push_back(idx);
                }
            }
            if(!spliced)
            {
                for(int n : controller_indices)
                {
                    result.push_back(n);
                }
            }
            zone->SetControllers(std::move(result));
        }
    }

    const std::vector<std::unique_ptr<ControllerTransform>>& transforms = tab_->GetControllerTransforms();
    std::vector<std::string> group;
    group.reserve((size_t)controller_indices.size());
    for(int idx : controller_indices)
    {
        if(idx < 0 || idx >= (int)transforms.size() || !transforms[(size_t)idx])
        {
            continue;
        }
        group.push_back(ControllerKeyName(transforms[(size_t)idx].get(), idx));
    }
    if(group.empty())
    {
        onRebuildTimelineModel();
        return;
    }

    // Materialize "all devices" into an explicit list once — must not call
    // deviceSelectedForPack() while pack_.devices is being filled (empty ⇒ all,
    // so the first push would filter out every subsequent controller).
    if(pack_.devices.empty())
    {
        std::vector<std::string> all;
        all.reserve(transforms.size());
        for(int i = 0; i < (int)transforms.size(); ++i)
        {
            ControllerTransform* transform = transforms[(size_t)i].get();
            if(!transform || transform->hidden_by_virtual)
            {
                continue;
            }
            all.push_back(ControllerKeyName(transform, i));
        }
        pack_.devices = std::move(all);
    }

    auto matches_group = [&](const std::string& name) {
        for(const std::string& g : group)
        {
            if(Action::NameMatches(name, g) || Action::NameMatches(g, name))
            {
                return true;
            }
        }
        return false;
    };

    std::vector<size_t> device_slots;
    for(size_t i = 0; i < pack_.devices.size(); ++i)
    {
        if(matches_group(pack_.devices[i]))
        {
            device_slots.push_back(i);
        }
    }
    if(device_slots.size() == group.size())
    {
        for(size_t i = 0; i < device_slots.size(); ++i)
        {
            pack_.devices[device_slots[i]] = group[i];
        }
    }

    onRebuildTimelineModel();
    if(status_label_)
    {
        if(ungrouped)
        {
            status_label_->setText(QStringLiteral(
                "Controller order updated for Sequence space."));
        }
        else
        {
            status_label_->setText(
                QStringLiteral("Reordered controllers in \u201c%1\u201d (Sequence space uses this order)")
                    .arg(scene_zone_name));
        }
    }
}

int ActionEditorDialog::ensureTrackForTarget(const Action::Target& target, const QString& label)
{
    for(int i = 0; i < (int)pack_.tracks.size(); ++i)
    {
        const Action::Target& existing = pack_.tracks[(size_t)i].target;
        if(existing.kind == target.kind
           && existing.room_fx == target.room_fx
           && existing.device_name == target.device_name
           && existing.zone_name == target.zone_name
           && existing.scene_zone_name == target.scene_zone_name
           && existing.flatten_leds == target.flatten_leds
           && existing.led_indices == target.led_indices)
        {
            return i;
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
    if(timeline_)
    {
        timeline_->cancelDrag();
    }
    applyFormToSelectedClip();

    const QVector<ActionTimelineWidget::Row>& built = timeline_->rows();
    if(row_index < 0 || row_index >= built.size())
    {
        if(built.isEmpty())
        {
            return;
        }
        row_index = 0;
    }

    const ActionTimelineWidget::Row& row = built[row_index];
    const int track = ensureTrackForTarget(row.target, row.label);
    Action::Clip clip;
    clip.effect_id = effect_id.toStdString();
    clip.start_ms = std::clamp(ms, 0, std::max(0, pack_.duration_ms - 1));
    clip.end_ms = std::min(pack_.duration_ms, clip.start_ms + 1000);
    if(clip.end_ms <= clip.start_ms)
    {
        clip.end_ms = clip.start_ms + 1;
    }
    clip.color = ToRGBColor(255, 0, 0);
    clip.color_from = ToRGBColor(255, 0, 0);
    clip.color_to = ToRGBColor(0, 128, 255);
    clip.period_ms = 800;
    clip.min_intensity = 0.15f;
    clip.max_intensity = 1.0f;
    clip.intensity = 1.0f;
    clip.direction = Action::Direction::Right;
    const bool multi = Action::TargetIsMultiDeviceGroup(row.target);
    clip.axis_space = multi ? Action::AxisSpace::Room : Action::AxisSpace::Device;
    clip.play_bounds = Action::DefaultPlayBoundsFor(row.target);
    clip.axis_mode = Action::AxisMode::Preset;
    clip.axis_yaw_deg = 0.0f;
    clip.axis_pitch_deg = 0.0f;
    clip.speed = 1.0f;
    clip.pulse_length = 0.25f;
    if(Action::IsMediaEffect(clip.effect_id))
    {
        clip.axis_space = Action::AxisSpace::Device;
        clip.play_bounds = Action::PlayBounds::TrackLights;
        clip.period_ms = 2000;
        clip.media_scroll = (clip.effect_id == "media_text");
        if(clip.effect_id == "media_text")
        {
            clip.media_text = "Hello";
            clip.color = ToRGBColor(255, 220, 60);
            clip.direction = Action::Direction::Left;
        }
    }
    else if(multi
            && (Action::script::UsesField(clip.effect_id)
                || Action::script::UsesParticles(clip.effect_id)
                || Action::script::UsesRibbons(clip.effect_id)))
    {
        clip.play_bounds = Action::DefaultPlayBoundsFor(row.target);
        clip.axis_space = Action::AxisSpace::Room;
    }
    Action::EnsureClipGradient(&clip);
    if(gradient_preset_)
    {
        const QString preset = gradient_preset_->currentData().toString();
        if(!preset.isEmpty())
        {
            applyGradientPresetToClip(&clip, preset);
        }
    }
    /* Layer lanes: the lane under the pointer when free, otherwise the first free lane, or a
       new lane on top, so a drop over a playing effect layers with it instead of hiding it. */
    {
        const bool own_row = timeline_->trackIndexForRow(row_index) == track;
        Action::Track& dest = pack_.tracks[(size_t)track];
        const int lanes_before = Action::TrackLayerCount(dest);
        clip.layer = Action::ChooseClipLayer(dest, clip.start_ms, clip.end_ms,
                                             own_row ? timeline_->laneHint() : lanes_before - 1);
        /* A new lane opens the row, so each stacked effect is visible in its own lane. */
        if(clip.layer >= lanes_before && !dest.clips.empty())
        {
            dest.layers_open = true;
        }
    }
    pack_.tracks[(size_t)track].clips.push_back(clip);
    selected_track_ = track;
    selected_clip_ = (int)pack_.tracks[(size_t)track].clips.size() - 1;
    timeline_->setPack(&pack_);
    timeline_->setSelectedClip(selected_track_, selected_clip_);
    // Solo preview must refresh via syncPreviewPackFromAuthoring, not raw pack_.
    markPreviewDirtyIfPlaying();
    applyClipToForm();
    updateSelectionActions();
    timeline_->requestContentRepaint();
    if(status_label_)
    {
        QString space_tip;
        if(clip.play_bounds == Action::PlayBounds::RoomBox)
        {
            space_tip = QStringLiteral("Play on whole room");
        }
        else if(row.target.kind == Action::TargetKind::SceneZone)
        {
            space_tip = QStringLiteral("Play on this zone, centred on it");
        }
        else
        {
            space_tip = QStringLiteral("Play on this track's lights");
        }
        const QString raw_id = effect_id.isEmpty()
            ? QString::fromStdString(Action::ClipFileId(clip))
            : effect_id;
        const QList<ActionCatalog::Entry> entries = ActionCatalog::LoadEntries(
            PluginSettingsPaths::ActionToolboxDir(tab_ ? tab_->resource_manager : nullptr));
        const QString title = ActionCatalog::EffectNameForId(entries, raw_id);
        status_label_->setText(QStringLiteral("Added %1 \u2014 %2").arg(title, space_tip));
    }
}

