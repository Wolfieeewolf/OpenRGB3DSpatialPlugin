// SPDX-License-Identifier: GPL-2.0-or-later

#include "ControllerDisplayUtils.h"

#include "LEDPosition3D.h"
#include "RGBController/RGBController.h"
#include "VirtualController3D.h"
#include "DeviceTypeUtils.h"

#include <QCoreApplication>

namespace ControllerDisplay
{

QString FromStd(const std::string& text)
{
    return QString::fromStdString(text).trimmed();
}

bool IsGenericDeviceName(const QString& name, device_type type)
{
    if(name.isEmpty())
    {
        return true;
    }

    const QString type_label = QString::fromStdString(PluginDeviceTypeToString(type));
    if(name.compare(type_label, Qt::CaseInsensitive) == 0)
    {
        return true;
    }

    static const char* kGenericLabels[] = {
        "Cooler",
        "Fan",
        "Mouse",
        "Keyboard",
        "GPU",
        "Motherboard",
        "DRAM",
        "LED Strip",
        "Mousemat",
        "Headset",
        "Light",
        "Speaker",
        "Case",
        "Storage",
        "Virtual",
    };

    for(const char* label : kGenericLabels)
    {
        if(name.compare(QString::fromUtf8(label), Qt::CaseInsensitive) == 0)
        {
            return true;
        }
    }

    return false;
}

QString FormatRgbControllerTitle(RGBControllerInterface* controller)
{
    if(!controller)
    {
        return QString();
    }

    /* RGBControllerAPI: GetDisplayName() honouring manually configured names. */
    const QString display = FromStd(controller->GetDisplayName());
    if(!display.isEmpty() && !IsGenericDeviceName(display, controller->GetDeviceType()))
    {
        return display;
    }

    const QString name = FromStd(controller->GetName());
    if(!name.isEmpty() && !IsGenericDeviceName(name, controller->GetDeviceType()))
    {
        return name;
    }

    const QString description = FromStd(controller->GetDescription());
    if(!description.isEmpty())
    {
        return description;
    }

    const QString vendor = FromStd(controller->GetVendor());
    if(!vendor.isEmpty())
    {
        return vendor;
    }

    if(!display.isEmpty())
    {
        return display;
    }
    return name;
}

QString PlacedDeviceName(const ControllerTransform& device)
{
    if(device.virtual_controller)
    {
        return QStringLiteral("[Custom] ") + FromStd(device.virtual_controller->GetName());
    }
    if(device.IsWaiting())
    {
        const std::string& name = device.saved_display_name.empty() ? device.saved_name : device.saved_display_name;
        return (device.saved_custom ? QStringLiteral("[Custom] ") : QString())
             + QCoreApplication::translate("ControllerDisplay", "%1 (not connected)").arg(FromStd(name));
    }
    QString name = FormatRgbControllerTitle(device.controller);
    if(device.granularity == 1 && device.item_idx < (int)device.controller->GetZoneCount())
    {
        name += QStringLiteral(" - ") + FromStd(device.controller->GetZoneDisplayName((unsigned int)device.item_idx));
    }
    else if(device.granularity == 2 && device.item_idx < (int)device.controller->GetLEDCount())
    {
        name += QStringLiteral(" - ") + FromStd(device.controller->GetLEDDisplayName((unsigned int)device.item_idx));
    }
    return name;
}

QString PlacedDeviceEntry(const ControllerTransform& device)
{
    const QString name = PlacedDeviceName(device);
    if(device.virtual_controller || device.saved_custom)
    {
        return name;
    }
    return (device.granularity == 1 ? QStringLiteral("[Zone] ")
            : device.granularity == 2 ? QStringLiteral("[LED] ") : QStringLiteral("[Device] ")) + name;
}

} // namespace ControllerDisplay
