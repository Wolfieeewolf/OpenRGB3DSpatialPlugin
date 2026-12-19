// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCaptureEffect3D.h"
#include "GameWrapperCaptureWidgets.h"
#include "EffectSliderRow.h"
#include "PluginCard.h"
#include "PluginCardSection.h"
#include "PluginStatusChip.h"
#include "PluginTheme.h"
#include "ControllerDisplayUtils.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"
#include "ui_GameWrapperAmbxBridgeCard.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QFont>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSpinBox>
#include <QSizePolicy>
#include <QUrl>
#include <QVBoxLayout>
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

static QString AmbxAsideDir()
{
    QString base = QString::fromLocal8Bit(qgetenv("LOCALAPPDATA"));
    if(base.isEmpty())
    {
        base = QDir::homePath() + QStringLiteral("/AppData/Local");
    }
    return QDir::toNativeSeparators(base + QStringLiteral("/OpenRGB/ambx"));
}

static bool AmbxAsideHas(const QString& file_name)
{
    return QFileInfo::exists(AmbxAsideDir() + QDir::separator() + file_name);
}

/** CamBXCOM InprocServer32 points at our COM DLL and the file still exists. */
static bool AmbxComLooksInstalled()
{
#ifdef _WIN32
    HKEY key = nullptr;
    const wchar_t* path =
        L"SOFTWARE\\Classes\\WOW6432Node\\CLSID\\{8C779023-BD0E-43A0-A876-C4A54E0A7D5C}\\InprocServer32";
    if(RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key) != ERROR_SUCCESS)
    {
        path = L"SOFTWARE\\Classes\\CLSID\\{8C779023-BD0E-43A0-A876-C4A54E0A7D5C}\\InprocServer32";
        if(RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key) != ERROR_SUCCESS)
        {
            return false;
        }
    }
    wchar_t buf[MAX_PATH]{};
    DWORD type = 0;
    DWORD bytes = sizeof(buf);
    const LONG st = RegQueryValueExW(key, nullptr, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &bytes);
    RegCloseKey(key);
    if(st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
    {
        return false;
    }
    const QString val = QDir::toNativeSeparators(QString::fromWCharArray(buf));
    const QFileInfo fi(val);
    if(!fi.exists())
    {
        return false;
    }
    if(fi.fileName().compare(QStringLiteral("amBX_InterfacesCOM.dll"), Qt::CaseInsensitive) != 0)
    {
        return false;
    }
    return val.contains(QStringLiteral("OpenRGB"), Qt::CaseInsensitive)
           || AmbxAsideHas(QStringLiteral("amBX_InterfacesCOM.dll"));
#else
    return false;
#endif
}

static QString AmbxInstallCommand()
{
    return QStringLiteral(
        "powershell -ExecutionPolicy Bypass -File .\\tools\\game_wrappers\\ambx\\install_ambx_bridge.ps1 -Mode local");
}

/** Signature of the placed controller list; rows rebuild only when it changes. */
static QString AmbxPinListSignature()
{
    QString sig;
    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    const std::vector<std::unique_ptr<ControllerTransform>>* list =
        provider ? provider->controllers() : nullptr;
    if(!list)
    {
        return sig;
    }
    for(const std::unique_ptr<ControllerTransform>& t : *list)
    {
        sig += QString::fromStdString(GameWrapperCapture::AmbxPinKey(t.get())) + QLatin1Char('\n');
    }
    return sig;
}

void GameWrapperCaptureEffect3D::MountAmbxSetup(QWidget* host)
{
    if(!host || ambx_bridge_card_)
        return;

    ambx_bridge_ui_ = std::make_unique<Ui::GameWrapperAmbxBridgeCard>();
    QWidget* bridge_body = new QWidget(host);
    ambx_bridge_ui_->setupUi(bridge_body);

    ambx_bridge_card_ = new PluginCard(host);
    ambx_bridge_card_->setTitle(QStringLiteral("Bridge"));
    ambx_bridge_card_->setSubtitle(
        QStringLiteral("Games talk amBX; the bridge sends the cube to OpenRGB."));
    ambx_bridge_card_->setStatus(QStringLiteral("…"), PluginTheme::Status::Off);
    ambx_bridge_card_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    if(QVBoxLayout* ol = ambx_bridge_ui_->outerLayout)
        ol->removeWidget(ambx_bridge_ui_->bodyContent);
    ambx_bridge_ui_->bodyContent->setParent(ambx_bridge_card_);
    ambx_bridge_card_->body()->addWidget(ambx_bridge_ui_->bodyContent);

    ambx_chip_com_ = new PluginStatusChip(ambx_bridge_ui_->chipComHost);
    ambx_chip_soft_ = new PluginStatusChip(ambx_bridge_ui_->chipSoftHost);
    ambx_chip_watch_ = new PluginStatusChip(ambx_bridge_ui_->chipWatchHost);
    auto mount_chip = [](QWidget* h, QWidget* chip) {
        QVBoxLayout* l = new QVBoxLayout(h);
        l->setContentsMargins(0, 0, 0, 0);
        l->addWidget(chip);
    };
    mount_chip(ambx_bridge_ui_->chipComHost, ambx_chip_com_);
    mount_chip(ambx_bridge_ui_->chipSoftHost, ambx_chip_soft_);
    mount_chip(ambx_bridge_ui_->chipWatchHost, ambx_chip_watch_);

    ambx_setup_detail_ = ambx_bridge_ui_->setupDetail;
    QPushButton* open_btn = ambx_bridge_ui_->openFolderButton;
    QPushButton* copy_btn = ambx_bridge_ui_->copyInstallButton;

    {
        QVBoxLayout* host_l = new QVBoxLayout(host);
        host_l->setContentsMargins(0, 0, 0, 0);
        host_l->addWidget(ambx_bridge_card_);
        bridge_body->deleteLater();
    }

    auto open_folder = []() {
        QDir().mkpath(AmbxAsideDir());
        QDesktopServices::openUrl(QUrl::fromLocalFile(AmbxAsideDir()));
    };
    auto copy_install = []() {
        if(QClipboard* clip = QApplication::clipboard())
        {
            clip->setText(AmbxInstallCommand());
        }
    };

    QObject::connect(open_btn, &QPushButton::clicked, ambx_bridge_card_, open_folder);
    QObject::connect(copy_btn, &QPushButton::clicked, ambx_bridge_card_, copy_install);

    ambx_bridge_card_->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(ambx_bridge_card_, &QWidget::customContextMenuRequested, ambx_bridge_card_,
                     [this, open_folder, copy_install](const QPoint& pos) {
                         QMenu menu(ambx_bridge_card_);
                         menu.addAction(QStringLiteral("Open bridge folder"), ambx_bridge_card_, open_folder);
                         menu.addAction(QStringLiteral("Copy install command"), ambx_bridge_card_,
                                        copy_install);
                         menu.exec(ambx_bridge_card_->mapToGlobal(pos));
                     });

    QShortcut* folder_sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+A")), ambx_bridge_card_);
    folder_sc->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(folder_sc, &QShortcut::activated, ambx_bridge_card_, open_folder);

    RefreshAmbxSetupStatus();
}


void GameWrapperCaptureEffect3D::RefreshAmbxSetupStatus(bool force_probe)
{
    if(!ambx_bridge_card_ || !ambx_chip_com_ || !ambx_chip_soft_ || !ambx_chip_watch_)
    {
        return;
    }
    const long long now_ms = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count();
    static long long s_last_probe_ms = 0;
    static bool s_com = false;
    static bool s_soft = false;
    static bool s_watch = false;
    static bool s_test_shim = false;
    if(force_probe || s_last_probe_ms == 0 || now_ms - s_last_probe_ms >= 2000)
    {
        s_last_probe_ms = now_ms;
        s_com = AmbxComLooksInstalled();
        s_soft = AmbxAsideHas(QStringLiteral("ambx_soft_capture.exe"));
        s_watch = AmbxAsideHas(QStringLiteral("ambx_bridge_watch.exe"));
        s_test_shim =
            AmbxAsideHas(QStringLiteral("TestTool") + QDir::separator() + QStringLiteral("ambxrt.dll"));
    }

    ambx_chip_com_->setStatus(QStringLiteral("COM"),
                              s_com ? PluginTheme::Status::Active : PluginTheme::Status::Error);
    ambx_chip_soft_->setStatus(QStringLiteral("soft"),
                               s_soft ? PluginTheme::Status::Active : PluginTheme::Status::Off);
    ambx_chip_watch_->setStatus(QStringLiteral("watch"),
                                s_watch ? PluginTheme::Status::Active : PluginTheme::Status::Off);

    const bool healthy = s_com;
    if(ambx_setup_detail_)
    {
        ambx_setup_detail_->setVisible(!healthy);
    }
    ambx_bridge_card_->setStatus(healthy ? QStringLiteral("Ready") : QStringLiteral("Install"),
                                 healthy ? PluginTheme::Status::Active : PluginTheme::Status::Warning);
    ambx_bridge_card_->setToolTip(
        s_test_shim
            ? QStringLiteral("SDK Test Tool: run %LOCALAPPDATA%\\OpenRGB\\ambx\\Launch_amBX_TestTool.cmd "
                             "(not the Program Files copy). Right-click for Open folder / Copy install.")
            : QStringLiteral("Bridge under %LOCALAPPDATA%\\OpenRGB\\ambx and CamBXCOM registration. "
                             "Mouse / keyboard / menu share Open folder and Copy install."));
}


void GameWrapperCaptureEffect3D::RebuildAmbxPinRows()
{
    if(!ambx_pins_layout_)
        return;
    const QString sig = AmbxPinListSignature();
    if(sig == ambx_pins_sig_ && ambx_pins_layout_->count() > 0)
        return;
    ambx_pins_sig_ = sig;
    while(QLayoutItem* item = ambx_pins_layout_->takeAt(0))
    {
        if(item->widget())
            item->widget()->deleteLater();
        delete item;
    }

    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    const std::vector<std::unique_ptr<ControllerTransform>>* list =
        provider ? provider->controllers() : nullptr;
    if(!list || list->empty())
    {
        QLabel* empty = new QLabel(QStringLiteral("No lights placed in the room yet."), ambx_pins_host_);
        empty->setWordWrap(true);
        ambx_pins_layout_->addWidget(empty);
        if(ambx_lights_section_)
            ambx_lights_section_->setSummary(QStringLiteral("No lights yet"));
        return;
    }

    struct ZoneOpt
    {
        const char* label;
        int cell;
    };
    static const ZoneOpt kZones[] = {
        {"Auto", -1}, {"N", 1}, {"NE", 2}, {"E", 5}, {"SE", 8}, {"S", 7},
        {"SW", 6}, {"W", 3}, {"NW", 0}, {"Centre", 4}};

    auto zone_label = [](int cell) -> QString {
        for(const ZoneOpt& z : kZones)
        {
            if(z.cell == cell)
                return QString::fromLatin1(z.label);
        }
        return QStringLiteral("Auto");
    };

    int index = 0;
    int shown = 0;
    for(const std::unique_ptr<ControllerTransform>& t : *list)
    {
        const std::string key = GameWrapperCapture::AmbxPinKey(t.get());
        const int my_index = index++;
        if(key.empty())
        {
            continue;
        }
        GameWrapperCapture::AmbxPin pin;
        const std::map<std::string, GameWrapperCapture::AmbxPin>::const_iterator found =
            capture_settings_.ambx_pins.find(key);
        if(found != capture_settings_.ambx_pins.end())
        {
            pin = found->second;
        }

        PluginCard* card = new PluginCard(ambx_pins_host_);
        const QString name = ControllerDisplay::FormatControllerTransformLabel(t.get(), my_index);
        card->setTitle(name);
        card->setSubtitle(pin.enabled ? zone_label(pin.zone)
                                      : QStringLiteral("Off for amBX"));
        card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        QCheckBox* use = new QCheckBox(card);
        use->setChecked(pin.enabled);
        use->setText(QStringLiteral("On"));
        use->setToolTip(QStringLiteral("Light this device in amBX games (mouse / Space / right-click)."));
        use->setAccessibleName(QStringLiteral("Use %1 in amBX").arg(name));
        card->setHeaderWidget(use);

        QComboBox* zone = new QComboBox(card);
        for(const ZoneOpt& z : kZones)
        {
            zone->addItem(QString::fromLatin1(z.label), z.cell);
        }
        zone->setCurrentIndex(std::max(0, zone->findData(pin.zone)));
        zone->setToolTip(QStringLiteral("Auto follows the light's room position; a zone pins it there."));
        zone->setAccessibleName(QStringLiteral("amBX zone for %1").arg(name));
        card->body()->addWidget(zone);

        EffectSliderRow* bright = new EffectSliderRow(card);
        bright->setCaptionText(QStringLiteral("Bright"));
        bright->setSuffix(QStringLiteral(" %"));
        bright->configure(0, 100, pin.brightness,
                          EffectSpinOverSliderTip(QStringLiteral("Brightness in amBX games")));
        card->body()->addWidget(bright);
        zone->setEnabled(pin.enabled);
        bright->setEnabled(pin.enabled);

        auto apply = [this, key, use, zone, bright, card, zone_label]() {
            GameWrapperCapture::AmbxPin p;
            p.enabled = use->isChecked();
            p.zone = zone->currentData().toInt();
            p.brightness = bright->spinBox() ? bright->spinBox()->value() : 100;
            zone->setEnabled(p.enabled);
            bright->setEnabled(p.enabled);
            card->setSubtitle(p.enabled ? zone_label(p.zone) : QStringLiteral("Off for amBX"));
            if(p.IsDefault())
                capture_settings_.ambx_pins.erase(key);
            else
                capture_settings_.ambx_pins[key] = p;
            emit ParametersChanged();
        };
        QObject::connect(use, &QCheckBox::toggled, this, apply);
        QObject::connect(zone, QOverload<int>::of(&QComboBox::currentIndexChanged), this, apply);
        if(QSpinBox* spin = bright->spinBox())
        {
            QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this, apply);
        }

        card->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(card, &QWidget::customContextMenuRequested, card, [card, use, zone](const QPoint& pos) {
            QMenu menu(card);
            QAction* toggle = menu.addAction(use->isChecked() ? QStringLiteral("Turn off for amBX")
                                                              : QStringLiteral("Turn on for amBX"));
            QObject::connect(toggle, &QAction::triggered, use, [use]() { use->toggle(); });
            menu.addSeparator();
            for(int i = 0; i < zone->count(); ++i)
            {
                const int idx = i;
                QAction* za = menu.addAction(zone->itemText(idx));
                za->setEnabled(use->isChecked());
                QObject::connect(za, &QAction::triggered, zone, [zone, idx]() { zone->setCurrentIndex(idx); });
            }
            menu.exec(card->mapToGlobal(pos));
        });

        ambx_pins_layout_->addWidget(card);
        ++shown;
    }
    if(ambx_lights_section_)
    {
        ambx_lights_section_->setSummary(
            shown == 1 ? QStringLiteral("1 light")
                       : QStringLiteral("%1 lights").arg(shown));
    }
}


void GameWrapperCaptureEffect3D::MountAmbxLane(QWidget* host)
{
    if(!host || ambx_live_card_)
        return;

    ambx_live_card_ = new PluginCard(host);
    ambx_live_card_->setTitle(QStringLiteral("Live"));
    ambx_live_card_->setSubtitle(
        QStringLiteral("Top / Mid / Bottom radars — N is the front wall from your seat"));
    ambx_live_card_->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);
    ambx_live_card_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    QWidget* radars = new QWidget(ambx_live_card_);
    QHBoxLayout* radar_row = new QHBoxLayout(radars);
    radar_row->setContentsMargins(0, 0, 0, 0);
    radar_row->setSpacing(4);
    static const char* kBandNames[3] = {"Top", "Mid", "Bottom"};
    for(int band = 0; band < 3; ++band)
    {
        ambx_compass_[band] = new AmbxCompassPreview(radars);
        ambx_compass_[band]->setBandLabel(QString::fromLatin1(kBandNames[band]));
        ambx_compass_[band]->setToolTip(
            QStringLiteral("%1 height of the amBX cube (9 compass cells). "
                           "C = Spatial Anchor; N = front wall.")
                .arg(QString::fromLatin1(kBandNames[band])));
        radar_row->addWidget(ambx_compass_[band], 1);
    }
    ambx_live_card_->body()->addWidget(radars);

    /* Fan and rumble share one slim row under the radars, so the radars keep their full width. */
    QWidget* outputs = new QWidget(ambx_live_card_);
    QHBoxLayout* out_row = new QHBoxLayout(outputs);
    out_row->setContentsMargins(0, 0, 0, 0);
    out_row->setSpacing(4);
    ambx_fan_meter_ = new AmbxFanMeter(outputs);
    ambx_rumble_meter_ = new AmbxRumbleMeter(outputs);
    out_row->addWidget(ambx_fan_meter_, 1);
    out_row->addWidget(ambx_rumble_meter_, 1);
    ambx_live_card_->body()->addWidget(outputs);

    ambx_status_ = new QLabel(ambx_live_card_);
    ambx_status_->setWordWrap(true);
    ambx_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    ambx_status_->setText(QStringLiteral("Waiting for an amBX game"));
    ambx_status_->setToolTip(
        QStringLiteral("Three radars = Top / Mid / Bottom of the amBX 9\u00d73 cube from your seat."));
    ambx_live_card_->body()->addWidget(ambx_status_);

    QVBoxLayout* host_l = new QVBoxLayout(host);
    host_l->setContentsMargins(0, 0, 0, 0);
    host_l->addWidget(ambx_live_card_);
}
