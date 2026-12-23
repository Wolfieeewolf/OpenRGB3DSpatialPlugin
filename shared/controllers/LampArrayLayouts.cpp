// SPDX-License-Identifier: GPL-2.0-or-later

#include "LampArrayLayouts.h"
#include "PluginLog.h"

#include <chrono>
#include <thread>

#ifdef _WIN32
/* C++17 build: C++/WinRT uses the older coroutine headers; only blocking .get() is used here. */
#ifndef _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS
#define _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS
#endif
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Devices.Lights.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.h>
#endif

const char* LampArrayKindName(int kind)
{
    static const char* const names[] = {"Undefined", "Keyboard", "Mouse", "Game controller", "Peripheral",
                                        "Scene", "Notification", "Chassis", "Wearable", "Furniture", "Art",
                                        "Headset", "Microphone", "Speaker"};
    return (kind >= 0 && kind < (int)(sizeof(names) / sizeof(names[0]))) ? names[kind] : "Device";
}

std::string LampPurposesText(unsigned int purposes)
{
    static const char* const names[] = {"Control", "Accent", "Branding", "Status", "Illumination", "Presentation"};
    std::string text;
    for(int bit = 0; bit < 6; bit++)
    {
        if(purposes & (1u << bit))
        {
            text += (text.empty() ? "" : ", ");
            text += names[bit];
        }
    }
    return text.empty() ? std::string("Undefined") : text;
}

#ifdef _WIN32
namespace
{
unsigned int HexAfter(const std::string& text, const char* tag)
{
    const size_t at = text.find(tag);
    if(at == std::string::npos)
    {
        return 0;
    }
    try
    {
        return (unsigned int)std::stoul(text.substr(at + std::char_traits<char>::length(tag), 4), nullptr, 16);
    }
    catch(...)
    {
        return 0;
    }
}

void ReadOnThisThread(std::vector<LampArrayLayout>& out)
{
    using namespace winrt::Windows::Devices;
    try
    {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    }
    catch(...)
    {
        /* Already in an apartment: WinRT calls still work. */
    }
    try
    {
        const Enumeration::DeviceInformationCollection devices = Enumeration::DeviceInformation::FindAllAsync(Lights::LampArray::GetDeviceSelector()).get();
        for(const Enumeration::DeviceInformation& info : devices)
        {
            Lights::LampArray lamp_array = Lights::LampArray::FromIdAsync(info.Id()).get();
            if(!lamp_array)
            {
                continue;
            }
            LampArrayLayout layout;
            layout.device_name = winrt::to_string(info.Name());
            layout.device_id = winrt::to_string(info.Id());
            std::string upper = layout.device_id;
            for(char& c : upper)
            {
                c = (char)std::toupper((unsigned char)c);
            }
            /* Virtual HID Framework: the maker's driver presents the LampArray, so the layout is
               its sketch and only exists on Windows (e.g. Logitech G560). */
            layout.is_virtual = upper.find("HID_DEVICE_SYSTEM_VHF") != std::string::npos;
            layout.vendor_id = lamp_array.HardwareVendorId();
            layout.product_id = lamp_array.HardwareProductId();
            if(layout.vendor_id == 0)
            {
                layout.vendor_id = HexAfter(upper, "VID_");
                layout.product_id = HexAfter(upper, "PID_");
            }
            layout.kind = (int)lamp_array.LampArrayKind();
            layout.hardware_version = lamp_array.HardwareVersion();
            layout.min_update_interval_ms =
                std::chrono::duration<double, std::milli>(lamp_array.MinUpdateInterval()).count();
            layout.is_enabled = lamp_array.IsEnabled();
            layout.is_connected = lamp_array.IsConnected();
            layout.brightness_level = lamp_array.BrightnessLevel();
            layout.supports_virtual_keys = lamp_array.SupportsVirtualKeys();
            const winrt::Windows::Foundation::Numerics::float3 box = lamp_array.BoundingBox();
            layout.width_mm = box.x * 1000.0f;
            layout.height_mm = box.y * 1000.0f;
            layout.depth_mm = box.z * 1000.0f;
            const int count = lamp_array.LampCount();
            for(int i = 0; i < count; i++)
            {
                const Lights::LampInfo lamp = lamp_array.GetLampInfo(i);
                const winrt::Windows::Foundation::Numerics::float3 p = lamp.Position();
                LampArrayLamp entry;
                entry.x_mm = p.x * 1000.0f;
                entry.y_mm = p.y * 1000.0f;
                entry.z_mm = p.z * 1000.0f;
                entry.purposes = (unsigned int)lamp.Purposes();
                entry.red_levels = lamp.RedLevelCount();
                entry.green_levels = lamp.GreenLevelCount();
                entry.blue_levels = lamp.BlueLevelCount();
                entry.gain_levels = lamp.GainLevelCount();
                const winrt::Windows::Foundation::IReference<winrt::Windows::UI::Color> fixed = lamp.FixedColor();
                if(fixed)
                {
                    const winrt::Windows::UI::Color c = fixed.Value();
                    entry.has_fixed_color = true;
                    entry.fixed_color = ((unsigned int)c.R << 16) | ((unsigned int)c.G << 8) | c.B;
                }
                entry.update_latency_ms = std::chrono::duration<double, std::milli>(lamp.UpdateLatency()).count();
                layout.lamps.push_back(entry);
            }
            if(layout.supports_virtual_keys)
            {
                for(int vk = 1; vk < 255; vk++)
                {
                    for(const int index : lamp_array.GetIndicesForKey((winrt::Windows::System::VirtualKey)vk))
                    {
                        if(index >= 0 && index < (int)layout.lamps.size())
                        {
                            layout.lamps[(size_t)index].virtual_keys.push_back(vk);
                        }
                    }
                }
            }
            out.push_back(std::move(layout));
        }
    }
    catch(const winrt::hresult_error& e)
    {
        LOG_WARNING("[OpenRGB3DSpatialPlugin] Reading LampArray layouts failed: %s", winrt::to_string(e.message()).c_str());
    }
    catch(const std::exception& e)
    {
        LOG_WARNING("[OpenRGB3DSpatialPlugin] Reading LampArray layouts failed: %s", e.what());
    }
}
}
#endif

std::vector<LampArrayLayout> ReadLampArrayLayouts()
{
    std::vector<LampArrayLayout> layouts;
#ifdef _WIN32
    /* WinRT may not block on an STA thread (Qt's UI thread), so read on a short-lived worker. */
    std::thread worker([&layouts]() { ReadOnThisThread(layouts); });
    worker.join();
#endif
    return layouts;
}
