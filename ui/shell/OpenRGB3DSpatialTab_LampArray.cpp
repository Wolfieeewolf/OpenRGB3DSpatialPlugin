// SPDX-License-Identifier: GPL-2.0-or-later

/* "From device": builds custom controller layouts from the physical layout HID LampArray
   devices report (Windows Dynamic Lighting). OpenRGB keeps driving the device; only the
   positions come from Windows. Once OpenRGB passes positions through RGBController, this
   can read them from there instead (and work on every system). */

#include "OpenRGB3DSpatialTab.h"
#include "LampArrayLayouts.h"
#include "VirtualController3D.h"
#include "PluginLog.h"
#include "PluginSettingsPaths.h"

#include <fstream>

#include <QMessageBox>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>
#include <tuple>

namespace
{
std::string Upper(std::string s)
{
    for(char& c : s)
    {
        c = (char)std::toupper((unsigned char)c);
    }
    return s;
}

/* OpenRGB's location for USB HID devices holds the same "VID_xxxx&PID_yyyy" path part. */
RGBControllerInterface* FindOpenRgbDevice(const std::vector<RGBControllerInterface*>& controllers,
                                          const LampArrayLayout& layout)
{
    char ids[32];
    std::snprintf(ids, sizeof(ids), "VID_%04X&PID_%04X", layout.vendor_id & 0xFFFF, layout.product_id & 0xFFFF);
    const std::string device_name = Upper(layout.device_name);
    RGBControllerInterface* by_name = nullptr;
    for(RGBControllerInterface* c : controllers)
    {
        if(!c)
        {
            continue;
        }
        if(Upper(c->GetLocation()).find(ids) != std::string::npos)
        {
            return c;
        }
        const std::string name = Upper(c->GetName());
        if(!by_name && !device_name.empty() && name.find(device_name) != std::string::npos)
        {
            by_name = c;
        }
    }
    return by_name;
}

/* Largest of 10 / 5 / 2 / 1 mm cells that keeps every lamp in its own cell. */
float PickCellMm(const LampArrayLayout& layout)
{
    for(const float cell : {10.0f, 5.0f, 2.0f, 1.0f})
    {
        std::set<std::tuple<int, int, int>> used;
        bool clash = false;
        for(const LampArrayLamp& lamp : layout.lamps)
        {
            const std::tuple<int, int, int> key{(int)std::floor(lamp.x_mm / cell), (int)std::floor(lamp.y_mm / cell),
                                               (int)std::floor(lamp.z_mm / cell)};
            clash = clash || !used.insert(key).second;
        }
        if(!clash)
        {
            return cell;
        }
    }
    return 1.0f;
}

/* Which side an OpenRGB LED is on, from its zone and LED names: x -1 left / +1 right,
   y -1 top / +1 bottom, z -1 front / +1 rear (back). 0 = not named. */
struct SideHint { int x = 0; int y = 0; int z = 0; };

SideHint HintFromName(const std::string& text)
{
    std::string t;
    for(const char c : text)
    {
        t += (char)std::tolower((unsigned char)c);
    }
    const auto has = [&t](const char* word) { return t.find(word) != std::string::npos; };
    SideHint h;
    h.x = has("left") ? -1 : has("right") ? 1 : 0;
    h.y = has("top") || has("upper") ? -1 : has("bottom") || has("lower") ? 1 : 0;
    h.z = has("front") ? -1 : has("rear") || has("back") ? 1 : 0;
    return h;
}

/* lamp_for_led[i] = the lamp OpenRGB LED i is. Windows lists lamps in the device's own order,
   but OpenRGB drivers may order LEDs differently (the G560 driver: Left Front, Right Front,
   Left Rear, Right Rear; the lamps: left, left, right, right). When OpenRGB's names say a
   side, LEDs are paired with the lamps on that side; otherwise LED i is lamp i. */
std::vector<unsigned int> MatchLampsToLeds(RGBControllerInterface* device, const LampArrayLayout& layout, unsigned int count)
{
    std::vector<unsigned int> order(count);
    for(unsigned int i = 0; i < count; i++)
    {
        order[i] = i;
    }
    std::vector<SideHint> hints(count);
    bool any_hint = false;
    for(unsigned int i = 0; i < count; i++)
    {
        std::string names = device->GetLEDName(i);
        for(unsigned int zone = 0; zone < device->GetZoneCount(); zone++)
        {
            const unsigned int start = device->GetZoneStartIndex(zone);
            if(i >= start && i < start + device->GetLEDsInZone(zone))
            {
                names += " " + device->GetZoneName(zone);
            }
        }
        hints[i] = HintFromName(names);
        any_hint = any_hint || hints[i].x || hints[i].y || hints[i].z;
    }
    if(!any_hint || count > 8)
    {
        return order;
    }
    /* Each lamp's side relative to the middle of all lamps. */
    float cx = 0.0f, cy = 0.0f, cz = 0.0f;
    for(unsigned int i = 0; i < count; i++)
    {
        cx += layout.lamps[i].x_mm;
        cy += layout.lamps[i].y_mm;
        cz += layout.lamps[i].z_mm;
    }
    cx /= count;
    cy /= count;
    cz /= count;
    const auto side = [](float v, float centre) { return v < centre - 0.5f ? -1 : (v > centre + 0.5f ? 1 : 0); };
    const auto score = [&](const std::vector<unsigned int>& o) {
        int total = 0;
        for(unsigned int i = 0; i < count; i++)
        {
            const LampArrayLamp& lamp = layout.lamps[o[i]];
            const int sx = side(lamp.x_mm, cx), sy = side(lamp.y_mm, cy), sz = side(lamp.z_mm, cz);
            total += hints[i].x * sx + hints[i].y * sy + hints[i].z * sz;
        }
        return total;
    };
    /* Up to 8 LEDs: try every pairing, keep the best (the plain order wins ties). */
    std::vector<unsigned int> best = order;
    int best_score = score(order);
    std::vector<unsigned int> trial = order;
    while(std::next_permutation(trial.begin(), trial.end()))
    {
        const int s = score(trial);
        if(s > best_score)
        {
            best_score = s;
            best = trial;
        }
    }
    return best;
}

/* Preset category for a LampArrayKind (the Custom Controller editor's category ids). */
const char* CategoryForKind(int kind)
{
    switch(kind)
    {
        case 1: return "keyboards";
        case 2: return "mouses";
        case 7: return "cases";
        case 11: return "headsets";
        case 13: return "speakers";
        default: return "other";
    }
}

/* Brand from the USB vendor ID, for the common RGB makers; empty if unknown. */
std::string BrandForVendor(unsigned int vendor_id)
{
    switch(vendor_id)
    {
        case 0x046D: return "Logitech";
        case 0x1532: return "Razer";
        case 0x1B1C: return "Corsair";
        case 0x0B05: return "ASUS";
        case 0x045E: return "Microsoft";
        case 0x1038: return "SteelSeries";
        case 0x0951: case 0x03F0: return "HyperX";
        case 0x3434: return "Keychron";
        case 0x1E7D: return "ROCCAT";
        case 0x2516: return "Cooler Master";
        default: return std::string();
    }
}

/* Everything the device reports, sorted for the OpenRGB ask (Documentation/lamparray-data.md):
   "hid" is the HID LampArray data, the same on every OS once OpenRGB passes it on;
   "windows_only" is what Windows adds on top; "openrgb" is what plugins get today. */
void WriteLampArrayReport(OpenRGBPluginAPIInterface* rm, const LampArrayLayout& layout,
                          RGBControllerInterface* device)
{
    nlohmann::json hid;
    hid["kind"] = LampArrayKindName(layout.kind);
    hid["vendor_id"] = layout.vendor_id;
    hid["product_id"] = layout.product_id;
    hid["hardware_version"] = layout.hardware_version;
    hid["bounding_box_mm"] = {layout.width_mm, layout.height_mm, layout.depth_mm};
    hid["min_update_interval_ms"] = layout.min_update_interval_ms;
    hid["lamp_count"] = layout.lamps.size();
    nlohmann::json lamps = nlohmann::json::array();
    for(size_t i = 0; i < layout.lamps.size(); i++)
    {
        const LampArrayLamp& lamp = layout.lamps[i];
        nlohmann::json entry;
        entry["id"] = i;
        entry["position_mm"] = {lamp.x_mm, lamp.y_mm, lamp.z_mm};
        entry["purposes"] = LampPurposesText(lamp.purposes);
        entry["levels_rgb_gain"] = {lamp.red_levels, lamp.green_levels, lamp.blue_levels, lamp.gain_levels};
        entry["programmable"] = !lamp.has_fixed_color;
        if(lamp.has_fixed_color)
        {
            char hex[8];
            std::snprintf(hex, sizeof(hex), "#%06X", lamp.fixed_color);
            entry["fixed_color"] = hex;
        }
        entry["update_latency_ms"] = lamp.update_latency_ms;
        if(!lamp.virtual_keys.empty())
        {
            entry["keys_windows_vk"] = lamp.virtual_keys;
        }
        lamps.push_back(entry);
    }
    hid["lamps"] = lamps;

    nlohmann::json windows_only;
    windows_only["device_name"] = layout.device_name;
    windows_only["device_id"] = layout.device_id;
    windows_only["dynamic_lighting_enabled"] = layout.is_enabled;
    windows_only["connected"] = layout.is_connected;
    windows_only["brightness_level"] = layout.brightness_level;
    windows_only["supports_virtual_keys"] = layout.supports_virtual_keys;

    nlohmann::json openrgb = nullptr;
    if(device)
    {
        openrgb = nlohmann::json::object();
        openrgb["name"] = device->GetName();
        openrgb["vendor"] = device->GetVendor();
        openrgb["description"] = device->GetDescription();
        openrgb["device_type"] = (int)device->GetDeviceType();
        openrgb["led_count"] = device->GetLEDCount();
        nlohmann::json zones = nlohmann::json::array();
        for(unsigned int z = 0; z < device->GetZoneCount(); z++)
        {
            nlohmann::json zone;
            zone["name"] = device->GetZoneName(z);
            zone["type"] = (int)device->GetZoneType(z);
            zone["leds"] = device->GetLEDsInZone(z);
            if(device->GetZoneMatrixMapWidth(z) > 0)
            {
                zone["matrix_wh"] = {device->GetZoneMatrixMapWidth(z), device->GetZoneMatrixMapHeight(z)};
            }
            nlohmann::json names = nlohmann::json::array();
            const unsigned int start = device->GetZoneStartIndex(z);
            for(unsigned int l = 0; l < device->GetLEDsInZone(z); l++)
            {
                names.push_back(device->GetLEDName(start + l));
            }
            zone["led_names"] = names;
            zones.push_back(zone);
        }
        openrgb["zones"] = zones;
    }

    nlohmann::json report;
    report["hid"] = hid;
    report["windows_only"] = windows_only;
    report["openrgb"] = openrgb;

    const filesystem::path dir = PluginSettingsPaths::PluginRoot(rm) / "lamparray";
    std::string stem;
    for(const char c : layout.device_name)
    {
        stem += std::isalnum((unsigned char)c) ? (char)std::tolower((unsigned char)c) : '_';
    }
    char ids[24];
    std::snprintf(ids, sizeof(ids), "_%04x_%04x", layout.vendor_id, layout.product_id);
    stem += ids;
    if(!PluginSettingsPaths::IsSafePathLeaf(stem + ".json"))
    {
        return;
    }
    std::error_code ec;
    filesystem::create_directories(dir, ec);
    std::ofstream file(dir / (stem + ".json"));
    if(file)
    {
        file << report.dump(2);
        LOG_INFO("[OpenRGB3DSpatialPlugin] LampArray report saved: %s", (dir / (stem + ".json")).string().c_str());
    }
}

int CellCount(float size_mm, float cell)
{
    return std::max(1, (int)std::ceil(size_mm / cell - 0.001f));
}
}

void OpenRGB3DSpatialTab::createLayoutFromDeviceClicked()
{
#ifndef _WIN32
    QMessageBox::information(this, tr("From device"),
                             tr("Reading layouts from devices uses Windows Dynamic Lighting, so it only works on Windows."));
#else
    if(!resource_manager)
    {
        return;
    }
    const std::vector<LampArrayLayout> layouts = ReadLampArrayLayouts();
    if(layouts.empty())
    {
        QMessageBox::information(this, tr("From device"),
                                 tr("No device reports its own layout. Only devices that support Windows "
                                    "Dynamic Lighting (HID LampArray) do."));
        return;
    }

    const std::vector<RGBControllerInterface*> controllers = resource_manager->GetRGBControllers();
    QStringList made;
    QStringList skipped;
    int last_index = -1;
    for(const LampArrayLayout& layout : layouts)
    {
        const QString device_label = QString::fromStdString(layout.device_name);
        RGBControllerInterface* device = FindOpenRgbDevice(controllers, layout);
        WriteLampArrayReport(resource_manager, layout, device);
        if(!device)
        {
            skipped << tr("%1: not found in OpenRGB").arg(device_label);
            continue;
        }
        const unsigned int led_count = device->GetLEDCount();
        if(led_count == 0 || layout.lamps.empty())
        {
            skipped << tr("%1: no LEDs").arg(device_label);
            continue;
        }

        const float cell = PickCellMm(layout);
        const int width = CellCount(layout.width_mm, cell);
        const int height = CellCount(layout.height_mm, cell);
        const int depth = CellCount(layout.depth_mm, cell);

        std::vector<GridLEDMapping> mappings;
        const unsigned int count = std::min<unsigned int>(led_count, (unsigned int)layout.lamps.size());
        const std::vector<unsigned int> lamp_for_led = MatchLampsToLeds(device, layout, count);
        for(unsigned int i = 0; i < count; i++)
        {
            const LampArrayLamp& lamp = layout.lamps[lamp_for_led[i]];
            GridLEDMapping mapping{};
            mapping.x = std::clamp((int)std::floor(lamp.x_mm / cell), 0, width - 1);
            mapping.y = std::clamp((int)std::floor(lamp.y_mm / cell), 0, height - 1);
            mapping.z = std::clamp((int)std::floor(lamp.z_mm / cell), 0, depth - 1);
            mapping.controller = device;
            mapping.granularity = 2;
            for(unsigned int zone = 0; zone < device->GetZoneCount(); zone++)
            {
                const unsigned int start = device->GetZoneStartIndex(zone);
                if(i >= start && i < start + device->GetLEDsInZone(zone))
                {
                    mapping.zone_idx = zone;
                    mapping.led_idx = i - start;
                }
            }
            mapping.controller_name = device->GetName();
            mapping.controller_location = device->GetLocation();
            mappings.push_back(mapping);
        }

        std::string name = device->GetName() + " (from device)";
        for(int n = 2; std::any_of(virtual_controllers.begin(), virtual_controllers.end(),
                                   [&name](const std::unique_ptr<VirtualController3D>& v) { return v && v->GetName() == name; });
            n++)
        {
            name = device->GetName() + " (from device " + std::to_string(n) + ")";
        }

        /* Depth: keep a layer only where LEDs are; each run of empty depth becomes one layer
           of the same total depth (a 180 mm speaker with LEDs at 55-63 mm gets 4 layers, not 18). */
        std::vector<bool> used(depth, false);
        for(const GridLEDMapping& m : mappings)
        {
            used[(size_t)m.z] = true;
        }
        std::vector<int> layer_of_cell(depth, 0);
        std::vector<float> layer_depths;
        std::vector<std::string> layer_names;
        float front_mm = 0.0f;
        for(int z = 0; z < depth; z++)
        {
            const float this_cell = (z == depth - 1) ? std::max(cell, layout.depth_mm - z * cell) : cell;
            const bool start_new = used[z] || layer_depths.empty() || used[z - 1];
            if(start_new)
            {
                layer_depths.push_back(0.0f);
                char label[64];
                std::snprintf(label, sizeof(label), used[z] ? "LEDs at %.0f mm" : "Empty from %.0f mm", front_mm);
                layer_names.push_back(label);
            }
            layer_of_cell[z] = (int)layer_depths.size() - 1;
            layer_depths.back() += this_cell;
            front_mm += this_cell;
        }
        for(GridLEDMapping& m : mappings)
        {
            m.z = layer_of_cell[(size_t)m.z];
        }

        std::unique_ptr<VirtualController3D> layout_ctrl = std::make_unique<VirtualController3D>(
            name, width, height, (int)layer_depths.size(), mappings, cell, cell, cell,
            std::vector<CustomControllerLightBlocker>(), std::vector<float>(), std::vector<float>(),
            layer_depths, layer_names);
        layout_ctrl->SetCategory(CategoryForKind(layout.kind));
        layout_ctrl->SetBrand(BrandForVendor(layout.vendor_id));
        layout_ctrl->SetModel(layout.device_name);
        last_index = (int)virtual_controllers.size();
        virtual_controllers.push_back(std::move(layout_ctrl));
        virtual_controller_json_files.push_back(std::string());
        SaveCustomController((unsigned int)last_index);

        QString line = tr("%1: %2 LEDs, %3 x %4 x %5 mm (%6 mm cells, %7 layers)")
                           .arg(QString::fromStdString(name)).arg(count)
                           .arg(layout.width_mm, 0, 'f', 0).arg(layout.height_mm, 0, 'f', 0)
                           .arg(layout.depth_mm, 0, 'f', 0).arg(cell, 0, 'f', 0).arg(layer_depths.size());
        if(led_count != layout.lamps.size())
        {
            line += tr(" (OpenRGB has %1 LEDs, the device reports %2 lamps: check the order)")
                        .arg(led_count).arg(layout.lamps.size());
        }
        made << line;
        LOG_INFO("[OpenRGB3DSpatialPlugin] Layout from device: %s", line.toStdString().c_str());
    }

    if(last_index >= 0)
    {
        UpdateCustomControllersList();
        UpdateAvailableControllersList();
        SelectAvailableControllerEntry(-1, last_index);
    }
    QString message;
    if(!made.isEmpty())
    {
        message += tr("Full device reports are saved in the plugin's lamparray folder.\n\n");
        message += tr("Made from what the device reports (a starting point; positions can be a sketch, "
                      "check them with Edit):\n\n") + made.join("\n");
    }
    if(!skipped.isEmpty())
    {
        message += (message.isEmpty() ? QString() : QStringLiteral("\n\n")) + tr("Skipped:\n") + skipped.join("\n");
    }
    QMessageBox::information(this, tr("From device"), message);
#endif
}
