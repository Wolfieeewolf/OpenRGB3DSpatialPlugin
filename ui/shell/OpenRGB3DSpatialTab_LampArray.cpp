// SPDX-License-Identifier: GPL-2.0-or-later

/* "Find layout": for a device with no layout, saves what OpenRGB (and, on Windows, HID
   LampArray) knows about it plus the user's notes, to send in so a preset can be made.
   Works on every OS; the LampArray part is Windows-only until OpenRGB passes it on.
   Devices that report their own LED positions natively can also build a layout straight
   away; virtual ones (the maker's driver's sketch) cannot. */

#include "OpenRGB3DSpatialTab.h"
#include "JsonFile.h"
#include "PluginUiUtils.h"
#include "LampArrayLayouts.h"
#include "VirtualController3D.h"
#include "PluginLog.h"
#include "PluginSettingsPaths.h"
#include "SpatialTabLedHelpers.h"

#include <QApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSysInfo>
#include <QUrl>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>
#include <thread>
#include <tuple>

static std::string Upper(std::string s)
{
    for(char& c : s)
    {
        c = (char)std::toupper((unsigned char)c);
    }
    return s;
}

/* OpenRGB's location for USB HID devices holds the same "VID_xxxx&PID_yyyy" path part. */
static RGBControllerInterface* FindOpenRgbDevice(const std::vector<RGBControllerInterface*>& controllers,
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
static float PickCellMm(const LampArrayLayout& layout)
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

namespace
{
/* Which side an OpenRGB LED is on, from its zone and LED names: x -1 left / +1 right,
   y -1 top / +1 bottom, z -1 front / +1 rear (back). 0 = not named. */
struct SideHint { int x = 0; int y = 0; int z = 0; };
} // namespace

static SideHint HintFromName(const std::string& text)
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

/* The zone a device-wide LED index falls in, and its index inside that zone. */
static bool ZoneOfLed(RGBControllerInterface* device, unsigned int led, unsigned int* zone, unsigned int* led_in_zone)
{
    for(unsigned int z = 0; z < device->GetZoneCount(); z++)
    {
        const unsigned int start = device->GetZoneStartIndex(z);
        if(led >= start && led < start + device->GetLEDsInZone(z))
        {
            *zone = z;
            *led_in_zone = led - start;
            return true;
        }
    }
    return false;
}

/* lamp_for_led[i] = the lamp OpenRGB LED i is. Windows lists lamps in the device's own order,
   but OpenRGB drivers may order LEDs differently (the G560 driver: Left Front, Right Front,
   Left Rear, Right Rear; the lamps: left, left, right, right). When OpenRGB's names say a
   side, LEDs are paired with the lamps on that side; otherwise LED i is lamp i. */
static std::vector<unsigned int> MatchLampsToLeds(RGBControllerInterface* device, const LampArrayLayout& layout, unsigned int count)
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
        unsigned int zone = 0, in_zone = 0;
        if(ZoneOfLed(device, i, &zone, &in_zone))
        {
            names += " " + device->GetZoneName(zone);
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

/* Preset category for a LampArrayKind (the Custom Controller editor's category ids); null if
   the kind says nothing more than OpenRGB's device type. */
static const char* CategoryForKind(int kind)
{
    switch(kind)
    {
        case 1: return "keyboards";
        case 2: return "mouses";
        case 7: return "cases";
        case 11: return "headsets";
        case 13: return "speakers";
        default: return nullptr;
    }
}

/* Brand from the USB vendor ID, for the common RGB makers; empty if unknown. */
static std::string BrandForVendor(unsigned int vendor_id)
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

static int CellCount(float size_mm, float cell)
{
    return std::max(1, (int)std::ceil(size_mm / cell - 0.001f));
}

static const char* const kPresetIssuesUrl = "https://gitlab.com/Wolfieeewolf/OpenRGB3DSpatialPresets/-/issues/new";

/* What OpenRGB tells plugins today. No serial or location path (private); only VID/PID. */
static nlohmann::json OpenRgbInfo(RGBControllerInterface* device)
{
    nlohmann::json info;
    info["name"] = device->GetName();
    info["vendor"] = device->GetVendor();
    info["description"] = device->GetDescription();
    info["device_type"] = (int)device->GetDeviceType();
    const std::string location = Upper(device->GetLocation());
    const size_t vid = location.find("VID_");
    const size_t pid = location.find("PID_");
    if(vid != std::string::npos && pid != std::string::npos)
    {
        info["usb_id"] = location.substr(vid + 4, 4) + ":" + location.substr(pid + 4, 4);
    }
    info["led_count"] = device->GetLEDCount();
    nlohmann::json zones = nlohmann::json::array();
    for(unsigned int z = 0; z < device->GetZoneCount(); z++)
    {
        nlohmann::json zone;
        zone["name"] = device->GetZoneName(z);
        zone["type"] = (int)device->GetZoneType(z);
        zone["leds"] = device->GetLEDsInZone(z);
        const unsigned int w = device->GetZoneMatrixMapWidth(z);
        const unsigned int h = device->GetZoneMatrixMapHeight(z);
        const unsigned int* map = device->GetZoneMatrixMapData(z);
        if(w > 0 && h > 0 && map)
        {
            nlohmann::json rows = nlohmann::json::array();
            for(unsigned int y = 0; y < h; y++)
            {
                rows.push_back(std::vector<unsigned int>(map + y * w, map + (y + 1) * w));
            }
            zone["matrix"] = rows;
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
    info["zones"] = zones;
    return info;
}

/* The HID LampArray data: the same on every OS once OpenRGB passes it on. */
static nlohmann::json LampArrayInfo(const LampArrayLayout& layout)
{
    nlohmann::json hid;
    hid["source"] = layout.is_virtual ? "virtual (maker's Windows driver)" : "native (the device)";
    hid["kind"] = LampArrayKindName(layout.kind);
    hid["hardware_version"] = layout.hardware_version;
    hid["bounding_box_mm"] = {layout.width_mm, layout.height_mm, layout.depth_mm};
    hid["min_update_interval_ms"] = layout.min_update_interval_ms;
    nlohmann::json lamps = nlohmann::json::array();
    for(size_t i = 0; i < layout.lamps.size(); i++)
    {
        const LampArrayLamp& lamp = layout.lamps[i];
        nlohmann::json entry;
        entry["id"] = i;
        entry["position_mm"] = {std::round(lamp.x_mm * 10.0f) / 10.0f, std::round(lamp.y_mm * 10.0f) / 10.0f,
                                std::round(lamp.z_mm * 10.0f) / 10.0f};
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
    return hid;
}

bool OpenRGB3DSpatialTab::BuildLayoutFromLampArray(const LampArrayLayout& layout, RGBControllerInterface* device,
                                                   QString& line)
{
    const unsigned int led_count = device->GetLEDCount();
    if(led_count == 0 || layout.lamps.empty())
    {
        return false;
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
        ZoneOfLed(device, i, &mapping.zone_idx, &mapping.led_idx);
        mapping.controller_name = device->GetName();
        mapping.controller_location = device->GetLocation();
        mappings.push_back(mapping);
    }

    /* "Keyboard (from device)", then "Keyboard (from device 2)" and on. */
    const std::string name = PluginUiUniqueName(device->GetName() + " (from device",
                                                [this](const std::string& n) { return CustomControllerNameTaken(n + ")"); })
                             + ")";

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
    const char* category = CategoryForKind(layout.kind);
    const std::string brand = BrandForVendor(layout.vendor_id);
    layout_ctrl->SetCategory(category ? category : VirtualController3D::InferCategoryFromDevice(device));
    layout_ctrl->SetBrand(!brand.empty() ? brand : VirtualController3D::InferBrandFromDevice(device));
    layout_ctrl->SetModel(layout.device_name);
    const int last_index = AddNewCustomController(std::move(layout_ctrl));

    line = tr("%1: %2 LEDs, %3 x %4 x %5 mm (%6 mm cells, %7 layers)")
                       .arg(QString::fromStdString(name)).arg(count)
                       .arg(layout.width_mm, 0, 'f', 0).arg(layout.height_mm, 0, 'f', 0)
                       .arg(layout.depth_mm, 0, 'f', 0).arg(cell, 0, 'f', 0).arg(layer_depths.size());
    if(led_count != layout.lamps.size())
    {
        line += tr(" (OpenRGB has %1 LEDs, the device reports %2 lamps: check the order)")
                    .arg(led_count).arg(layout.lamps.size());
    }
    LOG_INFO("[OpenRGB3DSpatialPlugin] Layout from device: %s", line.toStdString().c_str());
    UpdateCustomControllersList();
    UpdateAvailableControllersList();
    SelectAvailableControllerEntry(EntryCustomController, last_index);
    return true;
}

void OpenRGB3DSpatialTab::deviceInfoClicked()
{
    /* Which OpenRGB devices also report a layout through HID LampArray (Windows only for now). */
    std::vector<LampArrayLayout> layouts;
    {
        /* Windows can take a while to list them: keep the window painting meanwhile. */
        QApplication::setOverrideCursor(Qt::WaitCursor);
        QEventLoop wait;
        std::thread reader([&layouts, &wait]() {
            layouts = ReadLampArrayLayouts();
            QMetaObject::invokeMethod(&wait, "quit", Qt::QueuedConnection);
        });
        wait.exec(QEventLoop::ExcludeUserInputEvents);
        reader.join();
        QApplication::restoreOverrideCursor();
    }
    /* After the wait: OpenRGB may have found or lost devices meanwhile. */
    const std::vector<RGBControllerInterface*> devices = resource_manager->GetRGBControllers();
    if(devices.empty())
    {
        QMessageBox::information(this, tr("Find layout"), tr("OpenRGB has no devices yet."));
        return;
    }
    std::vector<int> layout_for(devices.size(), -1);
    for(size_t i = 0; i < layouts.size(); i++)
    {
        RGBControllerInterface* match = FindOpenRgbDevice(devices, layouts[i]);
        for(size_t d = 0; d < devices.size(); d++)
        {
            if(devices[d] == match)
            {
                layout_for[d] = (int)i;
            }
        }
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Find layout"));
    QVBoxLayout* outer = new QVBoxLayout(&dialog);
    QLabel* intro = new QLabel(tr("No layout for your device? You have the device, so you're the best person to make "
                                  "it: press Make it myself, check it against the real thing, then Export and share it.\n\n"
                                  "Can't get it right? Save its info and ask for help. Someone else who owns the device "
                                  "may make it; layouts are only added when someone who owns the device has checked them. "
                                  "Nothing is sent from here: you attach the file yourself."));
    intro->setWordWrap(true);
    outer->addWidget(intro);

    QFormLayout* form = new QFormLayout();
    QComboBox* device_combo = new QComboBox();
    for(RGBControllerInterface* c : devices)
    {
        device_combo->addItem(QString::fromStdString(c->GetName()));
    }
    form->addRow(tr("Device:"), device_combo);
    QLabel* source_label = new QLabel();
    source_label->setWordWrap(true);
    form->addRow(tr("Layout data:"), source_label);

    QHBoxLayout* size_row = new QHBoxLayout();
    QDoubleSpinBox* size_spins[3];
    for(QDoubleSpinBox*& spin : size_spins)
    {
        spin = new QDoubleSpinBox();
        spin->setRange(0.0, 10000.0);
        spin->setDecimals(0);
        spin->setSuffix(tr(" mm"));
        spin->setSpecialValueText(tr("unknown"));
        size_row->addWidget(spin);
    }
    size_spins[0]->setToolTip(tr("Width"));
    size_spins[1]->setToolTip(tr("Height"));
    size_spins[2]->setToolTip(tr("Depth"));
    form->addRow(tr("Size (W x H x D):"), size_row);

    QPlainTextEdit* notes = new QPlainTextEdit();
    notes->setPlaceholderText(tr("Where are the LEDs? For example: a ring on the front, a strip along the top edge, "
                                 "two speakers with one light each that shines through front and back."));
    notes->setMaximumHeight(90);
    form->addRow(tr("LEDs:"), notes);

    QHBoxLayout* photo_row = new QHBoxLayout();
    QLabel* photo_label = new QLabel(tr("None"));
    QPushButton* photo_button = new QPushButton(tr("Add photo…"));
    photo_row->addWidget(photo_label, 1);
    photo_row->addWidget(photo_button);
    form->addRow(tr("Photo:"), photo_row);
    outer->addLayout(form);

    QString photo_path;
    connect(photo_button, &QPushButton::clicked, &dialog, [&]() {
        const QString picked = QFileDialog::getOpenFileName(&dialog, tr("Photo of the device"), QString(),
                                                            tr("Images (*.png *.jpg *.jpeg *.webp)"));
        if(!picked.isEmpty())
        {
            photo_path = picked;
            photo_label->setText(QFileInfo(picked).fileName());
        }
    });

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    QPushButton* save_button = buttons->addButton(tr("Save device info"), QDialogButtonBox::AcceptRole);
    QPushButton* build_button = buttons->addButton(tr("Build layout"), QDialogButtonBox::ActionRole);
    QPushButton* make_button = buttons->addButton(tr("Make it myself"), QDialogButtonBox::ActionRole);
    make_button->setToolTip(tr("Open the layout editor to make this device's layout"));
    bool make_it = false;
    connect(make_button, &QPushButton::clicked, &dialog, [&]() {
        make_it = true;
        dialog.reject();
    });
    build_button->setToolTip(tr("Make a layout from the LED positions the device reports itself"));
    outer->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(save_button, &QPushButton::clicked, &dialog, &QDialog::accept);

    auto refresh = [&]() {
        const int index = layout_for[(size_t)std::max(0, device_combo->currentIndex())];
        build_button->setEnabled(index >= 0 && !layouts[(size_t)index].is_virtual);
        if(index < 0)
        {
            source_label->setText(tr("None: the device doesn't report its own layout"));
            return;
        }
        const LampArrayLayout& layout = layouts[(size_t)index];
        source_label->setText(layout.is_virtual
                                  ? tr("Rough sketch from the maker's Windows driver (%1 lamps). Saved with the info, "
                                       "but too rough to build a layout from.").arg(layout.lamps.size())
                                  : tr("Reported by the device itself (%1 lamps): Build layout can use it.")
                                        .arg(layout.lamps.size()));
        if(size_spins[0]->value() == 0.0 && size_spins[1]->value() == 0.0 && size_spins[2]->value() == 0.0
           && !layout.is_virtual)
        {
            size_spins[0]->setValue(layout.width_mm);
            size_spins[1]->setValue(layout.height_mm);
            size_spins[2]->setValue(layout.depth_mm);
        }
    };
    connect(device_combo, &QComboBox::currentIndexChanged, &dialog, refresh);
    refresh();

    connect(build_button, &QPushButton::clicked, &dialog, [&]() {
        const size_t d = (size_t)device_combo->currentIndex();
        QString line;
        if(layout_for[d] >= 0 && IsConnected(resource_manager, devices[d])
           && BuildLayoutFromLampArray(layouts[(size_t)layout_for[d]], devices[d], line))
        {
            QMessageBox::information(&dialog, tr("Build layout"),
                                     tr("Made from what the device reports. Check it with Edit.\n\n") + line);
        }
    });

    if(dialog.exec() != QDialog::Accepted)
    {
        if(make_it)
        {
            createCustomControllerClicked();
        }
        return;
    }

    const size_t d = (size_t)device_combo->currentIndex();
    RGBControllerInterface* device = devices[d];
    if(!IsConnected(resource_manager, device))
    {
        QMessageBox::warning(this, tr("Find layout"), tr("That device isn't connected any more."));
        return;
    }
    nlohmann::json info;
    info["format"] = "OpenRGB3DSpatialDeviceInfo";
    info["version"] = 1;
    info["system"] = {{"os", QSysInfo::prettyProductName().toStdString()}, {"qt", qVersion()}};
    info["openrgb"] = OpenRgbInfo(device);
    info["lamparray"] = layout_for[d] >= 0 ? LampArrayInfo(layouts[(size_t)layout_for[d]]) : nlohmann::json(nullptr);
    nlohmann::json user;
    user["size_mm"] = {size_spins[0]->value(), size_spins[1]->value(), size_spins[2]->value()};
    user["leds"] = notes->toPlainText().toStdString();

    const std::string stem = VirtualController3D::PresetFilenameSlug(device->GetName());
    const filesystem::path dir = PluginSettingsPaths::PluginRoot(resource_manager) / "device-info" / FilePaths::FromUtf8(stem);
    std::error_code ec;
    filesystem::create_directories(dir, ec);
    if(!photo_path.isEmpty())
    {
        const QString photo_name = QStringLiteral("photo.") + QFileInfo(photo_path).suffix().toLower();
        const QString target = FilePaths::ToQString(dir / FilePaths::FromQString(photo_name));
        QFile::remove(target);
        if(QFile::copy(photo_path, target))
        {
            user["photo"] = photo_name.toStdString();
        }
    }
    info["user"] = user;

    if(!JsonFile::Write(dir / "device-info.json", info))
    {
        QMessageBox::warning(this, tr("Find layout"), tr("Couldn't save the device info."));
        return;
    }
    LOG_INFO("[OpenRGB3DSpatialPlugin] Device info saved: %s", FilePaths::ToUtf8(dir).c_str());
    QDesktopServices::openUrl(QUrl::fromLocalFile(FilePaths::ToQString(dir)));
    QMessageBox box(QMessageBox::Information, tr("Find layout"),
                    tr("Saved, and the folder is open. To ask for help, open a new issue on the presets page "
                       "and attach the files from that folder. It's a help-wanted request: the layout gets made "
                       "if someone who owns the device picks it up."),
                    QMessageBox::Close, this);
    QPushButton* open_issue = box.addButton(tr("Open presets page"), QMessageBox::ActionRole);
    box.exec();
    if(box.clickedButton() == open_issue)
    {
        QDesktopServices::openUrl(QUrl(QString::fromLatin1(kPresetIssuesUrl)));
    }
}
