// SPDX-License-Identifier: GPL-2.0-or-later

/* "From device": builds custom controller layouts from the physical layout HID LampArray
   devices report (Windows Dynamic Lighting). OpenRGB keeps driving the device; only the
   positions come from Windows. Once OpenRGB passes positions through RGBController, this
   can read them from there instead (and work on every system). */

#include "OpenRGB3DSpatialTab.h"
#include "LampArrayLayouts.h"
#include "VirtualController3D.h"
#include "PluginLog.h"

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

        /* Lamp i drives OpenRGB LED i (both are the device's own lamp order). */
        std::vector<GridLEDMapping> mappings;
        const unsigned int count = std::min<unsigned int>(led_count, (unsigned int)layout.lamps.size());
        for(unsigned int i = 0; i < count; i++)
        {
            const LampArrayLamp& lamp = layout.lamps[i];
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

        std::unique_ptr<VirtualController3D> layout_ctrl = std::make_unique<VirtualController3D>(
            name, width, height, depth, mappings, cell, cell, cell);
        layout_ctrl->SetCategory(Upper(LampArrayKindName(layout.kind)) == "KEYBOARD" ? "keyboards" : "");
        layout_ctrl->SetModel(layout.device_name);
        last_index = (int)virtual_controllers.size();
        virtual_controllers.push_back(std::move(layout_ctrl));
        virtual_controller_json_files.push_back(std::string());
        SaveCustomController((unsigned int)last_index);

        QString line = tr("%1: %2 LEDs, %3 x %4 x %5 mm (%6 mm cells)")
                           .arg(QString::fromStdString(name)).arg(count)
                           .arg(layout.width_mm, 0, 'f', 0).arg(layout.height_mm, 0, 'f', 0)
                           .arg(layout.depth_mm, 0, 'f', 0).arg(cell, 0, 'f', 0);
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
