// SPDX-License-Identifier: GPL-2.0-or-later

#include "OpenRGB3DSpatialTab.h"
#include "SpatialTabLedHelpers.h"
#include "PluginSettingsPaths.h"
#include "JsonFile.h"
#include "VirtualController3D.h"
#include "PluginLog.h"
#include "CustomControllerDialog.h"
#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QListWidget>
#include <QMessageBox>
#include <QSet>
#include <system_error>
#include <algorithm>

/* Keep presets-style nesting when the source path sits under a controllers/ root. */
static filesystem::path ControllerImportRelativePath(const filesystem::path& src)
{
    filesystem::path after_controllers;
    bool seen_controllers = false;
    for(const filesystem::path& part : src)
    {
        if(!seen_controllers)
        {
            if(part == "controllers")
            {
                seen_controllers = true;
            }
            continue;
        }
        after_controllers /= part;
    }
    if(seen_controllers && !after_controllers.empty())
    {
        return after_controllers;
    }
    return src.filename();
}

int OpenRGB3DSpatialTab::FindCustomController(const std::string& name, int skip_idx) const
{
    for(size_t i = 0; i < virtual_controllers.size(); i++)
    {
        if((int)i != skip_idx && virtual_controllers[i]->GetName() == name)
        {
            return (int)i;
        }
    }
    return -1;
}

int OpenRGB3DSpatialTab::AddNewCustomController(std::unique_ptr<VirtualController3D> controller)
{
    const int index = (int)virtual_controllers.size();
    virtual_controllers.push_back(std::move(controller));
    virtual_controller_json_files.push_back(std::string());
    SaveCustomController((unsigned int)index);
    return index;
}

static std::unique_ptr<VirtualController3D> CustomControllerFromDialog(const CustomControllerDialog& dialog)
{
    std::unique_ptr<VirtualController3D> controller = std::make_unique<VirtualController3D>(
        dialog.GetControllerName().toStdString(),
        dialog.GetGridWidth(),
        dialog.GetGridHeight(),
        dialog.GetGridDepth(),
        dialog.GetLEDMappings(),
        dialog.GetSpacingX(),
        dialog.GetSpacingY(),
        dialog.GetSpacingZ(),
        dialog.GetLightBlockers(),
        dialog.GetColumnWidthsMm(),
        dialog.GetRowHeightsMm(),
        dialog.GetLayerDepthsMm(),
        dialog.GetLayerNames(),
        dialog.GetLedsPerCluster());
    controller->SetCategory(dialog.GetPresetCategory().toStdString());
    controller->SetBrand(dialog.GetPresetBrand().toStdString());
    controller->SetModel(dialog.GetPresetModel().toStdString());
    controller->SetLightOutputLm(dialog.GetLightOutputLm());
    return controller;
}

bool OpenRGB3DSpatialTab::FreeCustomControllerName(const std::string& name, const VirtualController3D* keep)
{
    const int taken_by = FindCustomController(name, IndexOfVirtualController(keep));
    if(taken_by < 0)
    {
        return true;
    }
    if(QMessageBox::question(this, tr("Duplicate Name"),
                             tr("A custom controller named '%1' already exists.\n\nReplace it?")
                                 .arg(QString::fromStdString(name)),
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
    {
        SetObjectCreatorStatus(tr("Cancelled. Use a different name and try again."), true);
        return false;
    }
    RemoveVirtualControllerFromLibrary(taken_by);
    return true;
}

VirtualController3D* OpenRGB3DSpatialTab::SelectedCustomController() const
{
    const int row = customControllersList()->currentRow();
    return row >= 0 && row < (int)virtual_controllers.size() ? virtual_controllers[(size_t)row].get() : nullptr;
}

void OpenRGB3DSpatialTab::createCustomControllerClicked()
{
    CustomControllerDialog dialog(resource_manager, this);
    dialog.SetLayoutGridScaleMm(kWorldUnitMm);
    if(dialog.exec() != QDialog::Accepted
       || !FreeCustomControllerName(dialog.GetControllerName().toStdString(), nullptr))
    {
        return;
    }
    const int index = AddNewCustomController(CustomControllerFromDialog(dialog));
    UpdateCustomControllersList();
    UpdateAvailableControllersList();
    SelectAvailableControllerEntry(EntryCustomController, index);
}

void OpenRGB3DSpatialTab::exportCustomControllerClicked()
{
    const VirtualController3D* ctrl = SelectedCustomController();
    if(!ctrl)
    {
        return;
    }

    const filesystem::path controllers_dir = PluginSettingsPaths::ControllersDir(resource_manager);
    const std::string relative = VirtualController3D::PresetLibraryRelativePath(
        ctrl->GetCategory(), ctrl->GetBrand(), ctrl->GetName());
    const QString default_path = FilePaths::ToQString(controllers_dir / FilePaths::FromUtf8(relative));
    QString filename = QFileDialog::getSaveFileName(this, tr("Export portable controller preset"),
                                                    default_path,
                                                    PluginSettingsPaths::kControllerLayoutJsonFilter);
    if(filename.isEmpty())
    {
        return;
    }

    nlohmann::json export_data = ctrl->ToPortablePresetJson();

    std::string error;
    if(!JsonFile::Write(FilePaths::FromQString(filename), export_data, &error))
    {
        QMessageBox::critical(this, "Export Failed",
                              QString("Failed to write custom controller to:\n%1\n\n%2")
                                  .arg(filename, QString::fromStdString(error)));
        return;
    }
    QMessageBox::information(
        this,
        tr("Export Successful"),
        tr("Portable preset '%1' exported to:\n%2\n\n"
           "Uses controller_location \"1:1\" and OpenRGB device names — safe to share or submit to "
           "OpenRGB3DSpatialPresets.")
            .arg(QString::fromStdString(ctrl->GetName()), filename));
}

void OpenRGB3DSpatialTab::importCustomControllerClicked()
{
    const filesystem::path controllers_dir = PluginSettingsPaths::ControllersDir(resource_manager);
    const QString default_dir = FilePaths::ToQString(controllers_dir);

    const QStringList sources = QFileDialog::getOpenFileNames(
        this,
        "Import Controller Layouts",
        default_dir,
        PluginSettingsPaths::kControllerLayoutJsonFilter);
    if(sources.isEmpty())
    {
        return;
    }

    int copied = 0;
    int skipped = 0;
    int failed = 0;
    QStringList failed_names;

    for(const QString& src_q : sources)
    {
        const QFileInfo src_info(src_q);
        if(!src_info.exists() || !src_info.isFile())
        {
            failed++;
            failed_names.append(src_info.fileName());
            continue;
        }

        if(src_info.suffix().compare(QStringLiteral("json"), Qt::CaseInsensitive) != 0)
        {
            skipped++;
            continue;
        }

        const filesystem::path src_path = FilePaths::FromQString(src_info.absoluteFilePath());
        const filesystem::path relative = ControllerImportRelativePath(src_path);
        if(relative.empty()
           || FilePaths::HasDotDot(relative)
           || relative.is_absolute())
        {
            failed++;
            failed_names.append(src_info.fileName());
            continue;
        }
        const std::string relative_key = relative.generic_u8string();
        const filesystem::path dest_path = controllers_dir / relative;
        if(!FilePaths::StaysUnder(controllers_dir, dest_path))
        {
            failed++;
            failed_names.append(QString::fromStdString(relative_key));
            continue;
        }

        std::error_code exists_ec;
        if(filesystem::exists(dest_path, exists_ec) && !filesystem::equivalent(src_path, dest_path, exists_ec))
        {
            const QMessageBox::StandardButton reply = QMessageBox::question(
                this,
                "Replace File?",
                QString("'%1' already exists in the controllers folder.\n\nReplace it?")
                    .arg(QString::fromStdString(relative_key)),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No);
            if(reply != QMessageBox::Yes)
            {
                skipped++;
                continue;
            }
        }

        /* Read before anything is replaced: a broken file must not take a good one's place. */
        nlohmann::json layout_json;
        std::error_code same_ec;
        const bool already_there = filesystem::equivalent(src_path, dest_path, same_ec);
        if(!JsonFile::Read(src_path, &layout_json) || !VirtualController3D::FromJson(layout_json, {})
           || (!already_there && !JsonFile::Write(dest_path, layout_json))
           || !LoadControllerFromJsonFile(dest_path, true))
        {
            failed++;
            failed_names.append(QString::fromStdString(relative_key));
            continue;
        }

        copied++;
    }

    UpdateCustomControllersList();
    UpdateAvailableControllersList();

    QString summary = QString("Imported %1 controller file(s) into:\n%2")
                          .arg(copied)
                          .arg(default_dir);
    if(skipped > 0)
    {
        summary += QString("\n\nSkipped: %1").arg(skipped);
    }
    if(failed > 0)
    {
        summary += QString("\n\nFailed: %1 (%2)")
                       .arg(failed)
                       .arg(failed_names.join(QStringLiteral(", ")));
    }

    if(copied > 0)
    {
        RebindCustomControllerDeviceMappings();

        int unresolved_cells = 0;
        QSet<QString> missing_devices;
        for(const std::unique_ptr<VirtualController3D>& virtual_ctrl : virtual_controllers)
        {
            for(const GridLEDMapping& mapping : virtual_ctrl->GetMappings())
            {
                if(mapping.controller)
                {
                    continue;
                }

                ++unresolved_cells;
                if(!mapping.controller_name.empty()
                   && mapping.controller_name != "Unknown (not found on this system)")
                {
                    missing_devices.insert(QString::fromStdString(mapping.controller_name));
                }
            }
        }

        if(unresolved_cells > 0)
        {
            QStringList device_names = missing_devices.values();
            device_names.sort(Qt::CaseInsensitive);
            summary += QString(
                            "\n\n%1 grid cell(s) are waiting for matching OpenRGB devices.\n"
                            "Missing device name(s): %2\n\n"
                            "Cell assignments are preserved — connect devices with those exact names "
                            "and rescan, or edit the layout to remap.")
                            .arg(unresolved_cells)
                            .arg(device_names.join(QStringLiteral(", ")));
        }
    }

    if(copied > 0)
    {
        QMessageBox::information(this, "Import Complete", summary);
    }
    else
    {
        QMessageBox::warning(this, "Import", summary);
    }
}

void OpenRGB3DSpatialTab::editCustomControllerClicked()
{
    const VirtualController3D* virtual_ctrl = SelectedCustomController();
    if(!virtual_ctrl)
    {
        return;
    }

    CustomControllerDialog dialog(resource_manager, this);
    dialog.setWindowTitle("Edit Custom 3D Controller");
    dialog.LoadExistingController(virtual_ctrl->GetName(),
                                  virtual_ctrl->GetWidth(),
                                  virtual_ctrl->GetHeight(),
                                  virtual_ctrl->GetDepth(),
                                  virtual_ctrl->GetMappings(),
                                  virtual_ctrl->GetLightBlockers(),
                                  virtual_ctrl->GetColumnWidthsMm(),
                                  virtual_ctrl->GetRowHeightsMm(),
                                  virtual_ctrl->GetLayerDepthsMm(),
                                  virtual_ctrl->GetLayerNames(),
                                  virtual_ctrl->GetLedsPerCluster(),
                                  virtual_ctrl->GetCategory(),
                                  virtual_ctrl->GetBrand(),
                                  virtual_ctrl->GetModel());

    dialog.SetLayoutGridScaleMm(kWorldUnitMm);
    dialog.SetLightOutputLm(virtual_ctrl->GetLightOutputLm());

    if(dialog.exec() != QDialog::Accepted
       || !FreeCustomControllerName(dialog.GetControllerName().toStdString(), virtual_ctrl))
    {
        return;
    }
    const int index = IndexOfVirtualController(virtual_ctrl);
    if(index < 0)
    {
        return;
    }
    ReplaceCustomController(index, CustomControllerFromDialog(dialog));
    UpdateCustomControllersList();
}

void OpenRGB3DSpatialTab::ReplaceCustomController(int index, std::unique_ptr<VirtualController3D> controller)
{
    std::unique_ptr<VirtualController3D>& place = virtual_controllers[(size_t)index];
    place.swap(controller);
    for(int i = 0; i < (int)controller_transforms.size(); i++)
    {
        ControllerTransform& device = *controller_transforms[(size_t)i];
        if(device.virtual_controller == controller.get())
        {
            device.virtual_controller = place.get();
            RegenerateLEDPositions(device);
            SyncControllerLinkedReferencePoint(i);
        }
    }
    SaveCustomController((unsigned int)index);
    SceneListChanged();
    viewport->update();
}

void OpenRGB3DSpatialTab::deleteCustomControllerClicked()
{
    const VirtualController3D* to_delete = SelectedCustomController();
    if(!to_delete)
    {
        return;
    }
    const QString name = QString::fromStdString(to_delete->GetName());
    const bool in_scene = std::any_of(controller_transforms.begin(), controller_transforms.end(),
                                      [to_delete](const std::unique_ptr<ControllerTransform>& device) {
                                          return device->virtual_controller == to_delete;
                                      });
    if(QMessageBox::question(this, tr("Delete Custom Controller"),
                             (in_scene ? tr("Custom controller '%1' is in the 3D scene.\n\nRemove it from the scene and "
                                            "delete it from the library?")
                                       : tr("Delete custom controller '%1' from the library?")).arg(name),
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
    {
        return;
    }
    RemoveVirtualControllerFromLibrary(IndexOfVirtualController(to_delete));
    UpdateCustomControllersList();
    UpdateAvailableControllersList();
    SetObjectCreatorStatus(tr("Custom controller '%1' deleted.").arg(name));
}

void OpenRGB3DSpatialTab::RemoveVirtualControllerFromScene(const VirtualController3D* controller)
{
    bool removed = false;
    for(int i = (int)controller_transforms.size() - 1; i >= 0; i--)
    {
        if(controller_transforms[(size_t)i]->virtual_controller == controller)
        {
            EraseDevice(i);
            removed = true;
        }
    }
    if(removed)
    {
        SceneListChanged();
    }
}

void OpenRGB3DSpatialTab::DeleteCustomControllerFile(const std::string& relative_key)
{
    const filesystem::path dir = PluginSettingsPaths::ControllersDir(resource_manager);
    const filesystem::path file = dir / FilePaths::FromUtf8(relative_key);
    if(!relative_key.empty() && !FilePaths::HasDotDot(file) && FilePaths::StaysUnder(dir, file))
    {
        std::error_code failed;
        filesystem::remove(file, failed);
    }
}

void OpenRGB3DSpatialTab::RemoveVirtualControllerFromLibrary(int index)
{
    if(index < 0 || index >= (int)virtual_controllers.size())
    {
        return;
    }
    RemoveVirtualControllerFromScene(virtual_controllers[(size_t)index].get());
    DeleteCustomControllerFile(virtual_controller_json_files[(size_t)index]);
    virtual_controllers.erase(virtual_controllers.begin() + index);
    virtual_controller_json_files.erase(virtual_controller_json_files.begin() + index);
}

bool OpenRGB3DSpatialTab::LoadControllerFromJsonFile(const filesystem::path& json_path,
                                                     bool replace_if_same_filename)
{
    if(!filesystem::exists(json_path) || json_path.extension() != ".json")
    {
        return false;
    }

    /* Keep presets-style nesting (controllers/brand/device/<name>.json) on later save/delete. */
    const filesystem::path controllers_dir = PluginSettingsPaths::ControllersDir(resource_manager);
    if(!FilePaths::StaysUnder(controllers_dir, json_path))
    {
        return false;
    }
    std::error_code rel_ec;
    filesystem::path relative = filesystem::relative(json_path, controllers_dir, rel_ec);
    if(rel_ec || relative.empty() || FilePaths::HasDotDot(relative))
    {
        relative = json_path.filename();
    }
    if(FilePaths::HasDotDot(relative) || relative.is_absolute())
    {
        return false;
    }
    const std::string relative_key = relative.generic_u8string();

    const std::vector<std::string>::const_iterator known =
        std::find(virtual_controller_json_files.begin(), virtual_controller_json_files.end(), relative_key);
    const bool is_known = known != virtual_controller_json_files.end();
    if(is_known && !replace_if_same_filename)
    {
        return true;
    }

    nlohmann::json ctrl_json;
    std::string error;
    if(!JsonFile::Read(json_path, &ctrl_json, &error))
    {
        LOG_ERROR("[OpenRGB3DSpatialPlugin] Failed to load controller %s: %s", relative_key.c_str(), error.c_str());
        return false;
    }
    std::unique_ptr<VirtualController3D> loaded = VirtualController3D::FromJson(ctrl_json, resource_manager->GetRGBControllers());
    if(!loaded)
    {
        LOG_WARNING("[OpenRGB3DSpatialPlugin] Not a controller layout: %s", relative_key.c_str());
        return false;
    }
    if(is_known)
    {
        ReplaceCustomController((int)(known - virtual_controller_json_files.begin()), std::move(loaded));
        return true;
    }
    virtual_controllers.push_back(std::move(loaded));
    virtual_controller_json_files.push_back(relative_key);
    return true;
}

int OpenRGB3DSpatialTab::IndexOfVirtualController(const VirtualController3D* controller) const
{
    for(unsigned int i = 0; i < virtual_controllers.size(); i++)
    {
        if(virtual_controllers[i].get() == controller)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool OpenRGB3DSpatialTab::SaveCustomController(unsigned int index)
{
    if(index >= virtual_controllers.size())
    {
        return false;
    }

    const filesystem::path controllers_dir = PluginSettingsPaths::ControllersDir(resource_manager);

    VirtualController3D* ctrl = virtual_controllers[index].get();
    const std::string relative_key = VirtualController3D::PresetLibraryRelativePath(
        ctrl->GetCategory(), ctrl->GetBrand(), ctrl->GetName());
    const filesystem::path relative = FilePaths::FromUtf8(relative_key);
    if(relative.empty() || relative.is_absolute() || FilePaths::HasDotDot(relative))
    {
        LOG_ERROR("[OpenRGB3DSpatialPlugin] Refusing unsafe controller relative path: %s",
                  relative_key.c_str());
        return false;
    }
    const filesystem::path filepath = controllers_dir / relative;
    if(!FilePaths::StaysUnder(controllers_dir, filepath))
    {
        LOG_ERROR("[OpenRGB3DSpatialPlugin] Controller save escaped controllers dir: %s",
                  relative_key.c_str());
        return false;
    }

    if(virtual_controller_json_files[index] != relative_key)
    {
        DeleteCustomControllerFile(virtual_controller_json_files[index]);
    }
    virtual_controller_json_files[index] = relative_key;

    std::string error;
    if(!JsonFile::Write(filepath, virtual_controllers[index]->ToJson(), &error))
    {
        LOG_ERROR("[OpenRGB3DSpatialPlugin] Failed to write controller: %s - %s",
                  FilePaths::ToUtf8(filepath).c_str(), error.c_str());
        return false;
    }
    return true;
}

void OpenRGB3DSpatialTab::LoadCustomControllers()
{
    const filesystem::path dir_path = PluginSettingsPaths::ControllersDir(resource_manager);
    if(filesystem::exists(dir_path))
    {
        try
        {
            /* Sorted: directory order is arbitrary on Linux, so the list would shuffle. */
            std::vector<filesystem::path> files;
            for(const filesystem::directory_entry& entry : filesystem::recursive_directory_iterator(dir_path))
            {
                if(entry.is_regular_file() && entry.path().extension() == ".json")
                {
                    files.push_back(entry.path());
                }
            }
            std::sort(files.begin(), files.end());
            for(const filesystem::path& file : files)
            {
                LoadControllerFromJsonFile(file, false);
            }
        }
        catch(const std::exception& e)
        {
            LOG_WARNING("[OpenRGB3DSpatialPlugin] Failed while scanning controllers dir: %s", e.what());
        }
    }

    UpdateAvailableControllersList();
    UpdateCustomControllersList();
    RebindCustomControllerDeviceMappings();
}

void OpenRGB3DSpatialTab::RebindCustomControllerDeviceMappings()
{
    std::vector<RGBControllerInterface*> controllers = resource_manager->GetRGBControllers();
    for(unsigned int i = 0; i < virtual_controllers.size(); i++)
    {
        VirtualController3D* virtual_ctrl = virtual_controllers[i].get();
        if(virtual_ctrl->RebindControllerPointers(controllers))
        {
            SaveCustomController(i);
        }
    }

    for(const std::unique_ptr<ControllerTransform>& device : controller_transforms)
    {
        if(device->virtual_controller)
        {
            RegenerateLEDPositions(*device);
        }
    }

    RefreshHiddenControllerStates();

    viewport->SetControllerTransforms(&controller_transforms);
    viewport->update();
}

bool OpenRGB3DSpatialTab::CustomControllerHasUndetectedDevices(const VirtualController3D* virtual_ctrl) const
{
    if(!virtual_ctrl)
    {
        return true;
    }

    const std::vector<GridLEDMapping>& mappings = virtual_ctrl->GetMappings();
    for(const GridLEDMapping& mapping : mappings)
    {
        if(!mapping.controller_name.empty() && !mapping.controller)
        {
            return true;
        }
    }
    return false;
}

void OpenRGB3DSpatialTab::MarkControllerLedsUsed(RGBControllerInterface* controller,
                                                 std::vector<bool>& used_leds) const
{
    if(!controller || used_leds.empty())
    {
        return;
    }

    auto mark_led_used = [&](unsigned int zone_idx, unsigned int led_idx)
    {
        unsigned int global_led_idx = 0;
        if(TryGetObjectCreatorGlobalLedIndex(controller, zone_idx, led_idx, &global_led_idx) &&
           global_led_idx < used_leds.size())
        {
            used_leds[global_led_idx] = true;
        }
    };

    for(unsigned int i = 0; i < controller_transforms.size(); i++)
    {
        const ControllerTransform* ct = controller_transforms[i].get();
        if(ct->controller == controller)
        {
            for(unsigned int j = 0; j < ct->led_positions.size(); j++)
            {
                mark_led_used(ct->led_positions[j].zone_idx, ct->led_positions[j].led_idx);
            }
        }
        else if(ct->virtual_controller)
        {
            const std::vector<GridLEDMapping>& mappings = ct->virtual_controller->GetMappings();
            for(unsigned int j = 0; j < mappings.size(); j++)
            {
                if(mappings[j].controller != controller)
                {
                    continue;
                }
                mark_led_used(mappings[j].zone_idx, mappings[j].led_idx);
            }
        }
    }

    // LEDs claimed by custom controller definitions (even when not yet placed in the scene)
    // are unavailable for direct device/zone/LED add — only the custom entry remains.
    for(unsigned int i = 0; i < virtual_controllers.size(); i++)
    {
        const VirtualController3D* virtual_ctrl = virtual_controllers[i].get();

        const std::vector<GridLEDMapping>& mappings = virtual_ctrl->GetMappings();
        for(unsigned int j = 0; j < mappings.size(); j++)
        {
            if(mappings[j].controller != controller)
            {
                continue;
            }
            mark_led_used(mappings[j].zone_idx, mappings[j].led_idx);
        }
    }
}

bool OpenRGB3DSpatialTab::IsItemInScene(RGBControllerInterface* controller, int granularity, int item_idx) const
{
    if(!controller)
    {
        return false;
    }

    std::vector<bool> used_leds(controller->GetLEDCount(), false);
    MarkControllerLedsUsed(controller, used_leds);

    if(granularity == 0)
    {
        bool has_assignable = false;
        for(unsigned int i = 0; i < used_leds.size(); i++)
        {
            if(!IsAssignableControllerLed(controller, i))
            {
                continue;
            }
            has_assignable = true;
            if(!used_leds[i])
            {
                return false;
            }
        }
        return has_assignable;
    }
    else if(granularity == 1)
    {
        if(item_idx < 0 || item_idx >= (int)controller->GetZoneCount())
        {
            return true;
        }
        const zone selected_zone = controller->GetZone((unsigned int)item_idx);
        for(unsigned int led_idx = 0; led_idx < controller->GetLEDsInZone((unsigned int)item_idx); led_idx++)
        {
            unsigned int global_led_idx = selected_zone.start_idx + led_idx;
            if(!IsAssignableControllerLed(controller, global_led_idx))
            {
                continue;
            }
            if(global_led_idx < used_leds.size() && !used_leds[global_led_idx])
            {
                return false;
            }
        }
        // Zones with only blank filler slots (or fully assigned) are not available to add.
        return true;
    }
    else if(granularity == 2)
    {
        if(item_idx < 0)
        {
            return true;
        }
        unsigned int led_idx = (unsigned int)item_idx;
        if(!IsAssignableControllerLed(controller, led_idx))
        {
            return true;
        }
        return (led_idx >= used_leds.size()) ? true : used_leds[led_idx];
    }

    return false;
}

int OpenRGB3DSpatialTab::GetUnassignedZoneCount(RGBControllerInterface* controller) const
{
    if(!controller)
    {
        return 0;
    }

    std::vector<bool> used_leds(controller->GetLEDCount(), false);
    MarkControllerLedsUsed(controller, used_leds);

    int unassigned_count = 0;
    for(unsigned int zone_idx = 0; zone_idx < controller->GetZoneCount(); zone_idx++)
    {
        const zone z = controller->GetZone(zone_idx);
        bool zone_has_free_led = false;
        for(unsigned int led_idx = 0; led_idx < controller->GetLEDsInZone(zone_idx); led_idx++)
        {
            unsigned int global_led_idx = z.start_idx + led_idx;
            if(!IsAssignableControllerLed(controller, global_led_idx))
            {
                continue;
            }
            if(global_led_idx < used_leds.size() && !used_leds[global_led_idx])
            {
                zone_has_free_led = true;
                break;
            }
        }
        if(zone_has_free_led)
        {
            unassigned_count++;
        }
    }
    return unassigned_count;
}

int OpenRGB3DSpatialTab::GetUnassignedLEDCount(RGBControllerInterface* controller) const
{
    if(!controller)
    {
        return 0;
    }

    std::vector<bool> used_leds(controller->GetLEDCount(), false);
    MarkControllerLedsUsed(controller, used_leds);

    int free_count = 0;
    for(unsigned int i = 0; i < used_leds.size(); i++)
    {
        if(IsAssignableControllerLed(controller, i) && !used_leds[i])
        {
            free_count++;
        }
    }
    return free_count;
}
