// SPDX-License-Identifier: GPL-2.0-or-later

#include "OpenRGB3DSpatialTab.h"
#include "ListIndex.h"
#include "ZoneGrid3D.h"
#include "ViewportOverlay.h"
#include "ControllerDisplayUtils.h"
#include "GridSpaceUtils.h"
#include "PluginUiUtils.h"
#include "ObjectCreatorTabPanel.h"
#include "ReferencePointDialog.h"
#include "ZoneControllerPickerDialog.h"
#include <QMessageBox>
#include <QSignalBlocker>
#include <QVariant>
#include "ui_OpenRGB3DSpatialTab.h"
#include "PluginLog.h"
#include <QSizePolicy>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <algorithm>
#include <exception>

static std::vector<ZoneControllerPickerDialog::Entry> BuildZoneControllerEntries(
    const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
    const Zone3D* zone_for_edit)
{
    std::vector<ZoneControllerPickerDialog::Entry> entries;
    entries.reserve(controller_transforms.size());
    for(size_t i = 0; i < controller_transforms.size(); i++)
    {
        ZoneControllerPickerDialog::Entry entry;
        entry.label = ControllerDisplay::PlacedDeviceName(*controller_transforms[i]);
        if(zone_for_edit)
        {
            entry.checked = zone_for_edit->ContainsController((int)i);
        }
        entries.push_back(entry);
    }
    return entries;
}

static std::vector<const ControllerTransform*> DevicesListed(
    const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms)
{
    std::vector<const ControllerTransform*> devices;
    for(const std::unique_ptr<ControllerTransform>& device : controller_transforms)
    {
        devices.push_back(device.get());
    }
    return devices;
}

/* Puts the ticked devices in the zone. listed: the devices the form showed; some may have been
   removed from the scene while it was open. */
static void SetZoneDevices(Zone3D* zone, const std::vector<bool>& checked,
                           const std::vector<const ControllerTransform*>& listed,
                           const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms)
{
    zone->ClearControllers();
    for(size_t i = 0; i < controller_transforms.size(); i++)
    {
        const std::vector<const ControllerTransform*>::const_iterator at =
            std::find(listed.begin(), listed.end(), controller_transforms[i].get());
        if(at != listed.end() && checked[(size_t)(at - listed.begin())])
        {
            zone->AddController((int)i);
        }
    }
}

void OpenRGB3DSpatialTab::createZoneClicked()
{
    ZoneControllerPickerDialog* form = new ZoneControllerPickerDialog(this);
    form->setWindowTitle(tr("New zone"));
    form->setPromptText(tr("Controllers in this zone:"));
    form->setEntries(BuildZoneControllerEntries(controller_transforms, nullptr));
    form->addNameField(QString(), [this](const QString& name) {
        if(name.isEmpty())
        {
            return tr("Give the zone a name.");
        }
        if(zone_manager->GetZoneByName(name.toStdString()))
        {
            return tr("A zone with this name already exists.");
        }
        return QString();
    });
    const std::vector<const ControllerTransform*> listed = DevicesListed(controller_transforms);
    OpenObjectEditor(form, [this]() { ui->objectCreatorTabPanel->showZoneSection(); }, [this, listed](QDialog* d) {
        ZoneControllerPickerDialog* dialog = static_cast<ZoneControllerPickerDialog*>(d);
        SetZoneDevices(zone_manager->CreateZone(dialog->name().toStdString()), dialog->checkedStates(), listed,
                       controller_transforms);
        UpdateZonesList();
        SetLayoutDirty();
    });
}

void OpenRGB3DSpatialTab::editZoneClicked()
{
    Zone3D* zone = zone_manager->GetZone(zonesList()->currentRow());
    if(!zone)
    {
        return;
    }

    ZoneControllerPickerDialog* form = new ZoneControllerPickerDialog(this);
    form->setWindowTitle(tr("Edit zone: %1").arg(QString::fromStdString(zone->GetName())));
    form->setPromptText(tr("Controllers in this zone:"));
    form->setEntries(BuildZoneControllerEntries(controller_transforms, zone));
    const std::vector<const ControllerTransform*> listed = DevicesListed(controller_transforms);
    OpenObjectEditor(form, [this]() { ui->objectCreatorTabPanel->showZoneSection(); }, [this, zone, listed](QDialog* d) {
        /* The zone may have been deleted while the form was open. */
        bool still_there = false;
        for(int i = 0; i < zone_manager->GetZoneCount(); i++)
        {
            still_there = still_there || zone_manager->GetZone(i) == zone;
        }
        if(!still_there)
        {
            return;
        }
        SetZoneDevices(zone, static_cast<ZoneControllerPickerDialog*>(d)->checkedStates(), listed, controller_transforms);
        UpdateZonesList();
        SetLayoutDirty();
    });
}

void OpenRGB3DSpatialTab::deleteZoneClicked()
{
    const int row = zonesList()->currentRow();
    const Zone3D* zone = zone_manager->GetZone(row);
    if(!zone
       || QMessageBox::question(this, tr("Delete zone"),
                                tr("Delete the zone '%1'?").arg(QString::fromStdString(zone->GetName())),
                                QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes)
    {
        return;
    }

    zone_manager->DeleteZone(row);
    for(const std::unique_ptr<EffectInstance3D>& layer : effect_stack)
    {
        if(layer->zone_index >= 0)
        {
            layer->zone_index = IndexAfterErase(layer->zone_index, row);
        }
    }
    UpdateZonesList();
    UpdateEffectStackList();
    effectStackSelectionChanged(effectStackList()->currentRow());
    SetLayoutDirty();
}

void OpenRGB3DSpatialTab::zoneSelected(int index)
{
    editZoneButton()->setEnabled(index >= 0);
    deleteZoneButton()->setEnabled(index >= 0);
}

void OpenRGB3DSpatialTab::UpdateZonesList()
{
    QListWidget* list = zonesList();
    const int row = std::max(0, list->currentRow());
    {
        const QSignalBlocker block(list);
        list->clear();
        for(int i = 0; i < zone_manager->GetZoneCount(); i++)
        {
            const Zone3D* zone = zone_manager->GetZone(i);
            list->addItem(tr("%1 (%2 controllers)").arg(QString::fromStdString(zone->GetName())).arg(zone->GetControllerCount()));
        }
        list->setCurrentRow(std::min(row, list->count() - 1));
    }
    zoneSelected(list->currentRow());
    UpdateEffectZoneCombo();
}

void OpenRGB3DSpatialTab::PopulateZoneTargetCombo(QComboBox* combo, int saved_value)
{
    const QSignalBlocker block(combo);
    combo->clear();
    combo->addItem(tr("All controllers"), -1);
    for(int i = 0; i < zone_manager->GetZoneCount(); i++)
    {
        combo->addItem(tr("[Zone] %1").arg(QString::fromStdString(zone_manager->GetZone(i)->GetName())), i);
    }
    for(size_t i = 0; i < controller_transforms.size(); i++)
    {
        combo->addItem(ControllerDisplay::PlacedDeviceEntry(*controller_transforms[i]), kDeviceTargetBase - (int)i);
    }
    combo->setCurrentIndex(std::max(0, combo->findData(saved_value)));
}

QString OpenRGB3DSpatialTab::ZoneTargetLabel(int value) const
{
    if(value == -1)
    {
        return tr("All controllers");
    }
    if(value >= 0)
    {
        const Zone3D* zone = zone_manager->GetZone(value);
        return zone ? QString::fromStdString(zone->GetName()) : tr("Zone %1").arg(value);
    }
    const int i = kDeviceTargetBase - value;
    return i < (int)controller_transforms.size() ? ControllerDisplay::PlacedDeviceName(*controller_transforms[(size_t)i])
                                                 : tr("Controller %1").arg(i);
}

int OpenRGB3DSpatialTab::ResolveZoneTargetSelection(const QComboBox* combo) const
{
    const QVariant data = combo->currentData();
    return data.isValid() ? data.toInt() : -1;
}

void OpenRGB3DSpatialTab::UpdateEffectZoneCombo()
{
    PopulateZoneTargetCombo(effectZoneCombo(), ResolveZoneTargetSelection(effectZoneCombo()));
}

void OpenRGB3DSpatialTab::addRefPointClicked()
{
    ReferencePointDialog* form = new ReferencePointDialog(this);
    form->setCreateMode();
    form->setDefaultColor(0x00808080);
    OpenObjectEditor(form, [this]() { ui->objectCreatorTabPanel->showReferencePointSection(); },
                     [this](QDialog* d) {
        ReferencePointDialog& dialog = *static_cast<ReferencePointDialog*>(d);
        std::string name = dialog.name().toStdString();
        if(name.empty())
        {
            name = "Reference Point " + std::to_string(reference_points.size() + 1);
        }

        const int ref_index = AddReferencePoint(name, dialog.type(), static_cast<RGBColor>(dialog.displayColorRgb()));
        UpdateReferencePointsList();
        UpdateAvailableControllersList();
        SelectAvailableControllerEntry(EntryReferencePoint, ref_index);
        SelectSceneObject({SceneObjectKind::ReferencePoint, ref_index});
        SetLayoutDirty();
    });
}

void OpenRGB3DSpatialTab::EditReferencePoint(int ref_index)
{
    VirtualReferencePoint3D* ref_point = reference_points[(size_t)ref_index].get();
    ReferencePointDialog* form = new ReferencePointDialog(this);
    form->setEditMode();
    form->loadFrom(*ref_point);
    OpenObjectEditor(form, [this]() { ui->objectCreatorTabPanel->showReferencePointSection(); },
                     [this, ref_point](QDialog* d) {
        ReferencePointDialog& dialog = *static_cast<ReferencePointDialog*>(d);
        /* The point may have been deleted while the form was open. */
        int ref_index = -1;
        for(size_t i = 0; i < reference_points.size(); ++i)
        {
            if(reference_points[i].get() == ref_point)
            {
                ref_index = (int)i;
            }
        }
        if(ref_index < 0)
        {
            return;
        }

        std::string name = dialog.name().toStdString();
        if(name.empty())
        {
            name = ref_point->GetName();
        }

        ref_point->SetName(name);
        ref_point->SetType(dialog.type());
        ref_point->SetDisplayColor(static_cast<RGBColor>(dialog.displayColorRgb()));

        const SceneObject object{SceneObjectKind::ReferencePoint, ref_index};
        scene_controllers_.setTextAt(SceneRowOf(object), SceneEntryText(object));
        SetLayoutDirty();
        UpdateReferencePointsList();
        UpdateAvailableControllersList();
        SelectSceneObject(object);
    });
}

void OpenRGB3DSpatialTab::removeRefPointClicked()
{
    if(selected_object_.kind == SceneObjectKind::ReferencePoint)
    {
        EraseReferencePoint(selected_object_.index);
        SceneListChanged();
    }
}

void OpenRGB3DSpatialTab::UpdateReferencePointsList()
{
    QListWidget* list = referencePointsList();
    {
        const QSignalBlocker block(list);
        list->clear();
        for(int i = 0; i < (int)reference_points.size(); i++)
        {
            if(OwnerOfReferencePoint(i).kind != SceneObjectKind::None)
            {
                continue;
            }
            QListWidgetItem* item = new QListWidgetItem(QString::fromStdString(reference_points[i]->GetName()), list);
            item->setData(Qt::UserRole, i);
        }
    }
    refPointsEmptyLabel()->setVisible(list->count() == 0);
    RefreshSceneObjectControls();
    UpdateEffectOriginCombo();
}

void OpenRGB3DSpatialTab::MergePluginUiIntoSettings(nlohmann::json& settings) const
{
    settings["RoomGrid"]["Show"]       = viewport->GetShowRoomGridOverlay();
    settings["RoomGrid"]["Brightness"] = viewport->GetRoomGridBrightness();
    settings["RoomGrid"]["PointSize"]  = viewport->GetRoomGridPointSize();
    settings["RoomGrid"]["Step"]       = viewport->GetRoomGridStep();
    settings["RoomGrid"]["Mode"]       = viewport->GetRoomGridOverlayMode();
    settings["RoomGrid"]["RealLightReachMm"] = viewport->GetRealLightReachMm();
    settings["RoomGrid"]["RoomExposure"] = viewport->GetRoomExposure();

    settings["Viewport"]["ShowRoomGuideLabels"] = viewport->GetShowRoomGuideLabels();
    settings["Viewport"]["ShowToolStrip"] = viewport_overlay_->toolStripVisible();
    settings["Viewport"]["ShowViewButtons"] = viewport_overlay_->viewButtonsVisible();
    settings["Viewport"]["ShowMouseHint"] = viewport_overlay_->hintVisible();

    settings["LEDSpacing"]["X"] = default_led_spacing_x_;
    settings["LEDSpacing"]["Y"] = default_led_spacing_y_;
    settings["LEDSpacing"]["Z"] = default_led_spacing_z_;

    settings["Ui"]["LeftModeTab"] = ui->leftModeTabs->currentIndex();

    settings["Ui"]["ShowUndetectedAvailableControllers"] =
        ui->availableControllersPanel->showUndetectedControllers();
}

void OpenRGB3DSpatialTab::SavePluginUiSettings()
{
    try
    {
        nlohmann::json settings = GetPluginSettings();
        MergePluginUiIntoSettings(settings);
        SetPluginSettings(settings);
    }
    catch(const std::exception& e)
    {
        LOG_WARNING("[OpenRGB3DSpatialPlugin] Failed to save plugin UI settings: %s", e.what());
    }
}

void OpenRGB3DSpatialTab::BindSettingsPanels()
{
    profile_unsaved_banner_ = new QLabel(this);
    profile_unsaved_banner_->setObjectName(QStringLiteral("profileUnsavedBanner"));
    profile_unsaved_banner_->setWordWrap(false);
    profile_unsaved_banner_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    profile_unsaved_banner_->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    profile_unsaved_banner_->setText(
        tr("Unsaved Spatial changes \u2014 save your OpenRGB profile."));
    profile_unsaved_banner_->setToolTip(
        tr("Save in OpenRGB using File \u2192 Profiles, or layout and effect changes will be lost."));
    profile_unsaved_banner_->setVisible(false);
    profile_unsaved_banner_->setAutoFillBackground(true);
    profile_unsaved_banner_->setMargin(6);

    const QColor base = PluginUiPaletteColor(this, QPalette::Base);
    const QColor mid  = PluginUiPaletteColor(this, QPalette::Mid);
    const QColor warn = PluginUiBlendColors(base, mid, 0.55f);
    QPalette pal      = profile_unsaved_banner_->palette();
    pal.setColor(QPalette::Window, warn);
    pal.setColor(QPalette::WindowText, PluginUiReadableTextOn(warn, this));
    profile_unsaved_banner_->setPalette(pal);

    ui->rootVerticalLayout->insertWidget(0, profile_unsaved_banner_);

    ui->sceneObjectEditHostPanel->bindTab(this);
    ui->gridSettingsPanel->bindTab(this);
    ui->objectCreatorTabPanel->bindTab(this);
}

void OpenRGB3DSpatialTab::SetLayoutDirty(bool dirty)
{
    if(layout_dirty == dirty)
    {
        return;
    }
    layout_dirty = dirty;
    UpdateProfileDirtyBanner();
}

void OpenRGB3DSpatialTab::ClearLayoutDirty()
{
    SetLayoutDirty(false);
}

void OpenRGB3DSpatialTab::RefreshMappedLightsAnchor()
{
    Vector3D centre{};
    if(TryComputeLedCentroid(controller_transforms, &centre))
    {
        mapped_lights_anchor_ = centre;
        mapped_lights_anchor_valid_ = true;
        return;
    }
    mapped_lights_anchor_valid_ = false;
}

OpenRGB3DSpatialTab::StackOrigin OpenRGB3DSpatialTab::ChosenStackOrigin(const SpatialEffect3D& effect) const
{
    int chosen = effectOriginCombo()->currentIndex() >= 0 ? effectOriginCombo()->currentData().toInt() : kAnchorAutomatic;
    if(chosen == kAnchorAutomatic && !effect.UseLightsGrid())
    {
        /* Where the user sits, so that effects and game lighting are seen from there. */
        const std::vector<std::unique_ptr<VirtualReferencePoint3D>>::const_iterator user = std::find_if(reference_points.begin(), reference_points.end(),
                                       [](const std::unique_ptr<VirtualReferencePoint3D>& point) {
                                           return point && point->GetType() == REF_POINT_USER;
                                       });
        chosen = user != reference_points.end() ? (int)(user - reference_points.begin()) : kAnchorAutomatic;
    }
    StackOrigin origin;
    if(chosen == kAnchorRoom)
    {
        origin.mode = REF_MODE_ROOM_CENTER;
    }
    else if(chosen == kAnchorLayerLights)
    {
        origin.mode = REF_MODE_TARGET_ZONE_CENTER;
    }
    else if(chosen == kAnchorCorner)
    {
        origin.mode = REF_MODE_WORLD_ORIGIN;
    }
    else if(chosen == kAnchorLights)
    {
        origin.mode = REF_MODE_LED_CENTROID;
    }
    else if(chosen >= 0 && chosen < (int)reference_points.size() && reference_points[(size_t)chosen])
    {
        origin.mode  = REF_MODE_CUSTOM_POINT;
        origin.point = reference_points[(size_t)chosen]->GetPosition();
    }
    return origin;
}

void OpenRGB3DSpatialTab::ApplyStackOriginComboToEffect(SpatialEffect3D* effect)
{
    if(!effect)
    {
        return;
    }
    const StackOrigin origin = ChosenStackOrigin(*effect);
    if(origin.mode == REF_MODE_LED_CENTROID)
    {
        RefreshMappedLightsAnchor();
    }
    effect->SetReferenceMode(origin.mode);
    if(origin.mode == REF_MODE_CUSTOM_POINT)
    {
        effect->SetCustomReferencePoint(origin.point);
    }
}

GridContext3D OpenRGB3DSpatialTab::RoomGrid() const
{
    return GridContext3D(0.0f, MMToGridUnits(manual_room_width, kWorldUnitMm),
                         0.0f, MMToGridUnits(manual_room_height, kWorldUnitMm),
                         0.0f, MMToGridUnits(manual_room_depth, kWorldUnitMm),
                         kWorldUnitMm);
}

GridContext3D OpenRGB3DSpatialTab::MakeRoomGridWithMappedLightsAnchor()
{
    GridContext3D grid = RoomGrid();
    if(!mapped_lights_anchor_valid_)
    {
        RefreshMappedLightsAnchor();
    }
    if(mapped_lights_anchor_valid_)
    {
        grid.mapped_lights = mapped_lights_anchor_;
    }
    grid.light_spots = LightSpots(zone_manager.get(), controller_transforms, -1, ControllersUnderVirtuals(controller_transforms));
    return grid;
}

void OpenRGB3DSpatialTab::UpdateProfileDirtyBanner()
{
    if(profile_unsaved_banner_)
    {
        profile_unsaved_banner_->setVisible(layout_dirty);
    }
}
