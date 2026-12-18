// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCaptureEffect3D.h"
#include "GameWrapperCaptureWidgets.h"
#include "GameWrapperStatusCard.h"
#include "GameArtLookup.h"
#include "Game/Cs2GsiListener.h"
#include "GameWrapperSessionMonitor.h"
#include "Game/GameLightingBridge.h"
#include "Game/GameLightingFormat.h"
#include "EffectSliderRow.h"
#include "PluginCard.h"
#include "PluginCardSection.h"
#include "PluginStatusChip.h"
#include "PluginTheme.h"
#include "ControllerDisplayUtils.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"
#include "ui_GameWrapperCapturePanel.h"
#include "ui_GameWrapperMapControls.h"
#include "ui_GameWrapperChannelCard.h"
#include "ui_GameWrapperAmbxBridgeCard.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QMessageBox>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QTimer>
#include <QStackedWidget>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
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

static bool g_ambx_setup_force_probe = false;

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


namespace
{

struct SpatialDestInfo
{
    GameWrapperCapture::TargetDevice target;
    const char* label;
    const char* short_name;
};

const SpatialDestInfo kSpatialDestinations[] = {
    {GameWrapperCapture::TargetDevice::WholeRoom, "Whole room (any LED)", "whole room"},
    {GameWrapperCapture::TargetDevice::Desk, "Desk / mid band", "desk"},
    {GameWrapperCapture::TargetDevice::Floor, "Floor", "floor"},
    {GameWrapperCapture::TargetDevice::Ceiling, "Ceiling", "ceiling"},
    {GameWrapperCapture::TargetDevice::Left, "Left side", "left"},
    {GameWrapperCapture::TargetDevice::Right, "Right side", "right"},
};

struct ChannelLook
{
    QString label;
    QColor swatch;
    int lit = 0;
    float mean_r = 0;
    float mean_g = 0;
    float mean_b = 0;
    float variance = 0;
};

QString SpatialShortName(GameWrapperCapture::TargetDevice target)
{
    for(const SpatialDestInfo& d : kSpatialDestinations)
    {
        if(d.target == target)
        {
            return QString::fromUtf8(d.short_name);
        }
    }
    return QStringLiteral("?");
}

QString ControllerShortLabel(const std::string& key)
{
    const QString q = QString::fromStdString(key);
    if(q.startsWith(QStringLiteral("custom:")))
    {
        return q.mid(7);
    }
    const int at = q.indexOf(QLatin1Char('@'));
    QString name = at > 0 ? q.left(at) : q;
    if(name.size() > 28)
    {
        name = name.left(25) + QStringLiteral("…");
    }
    return name;
}

QString TargetsSummary(const GameWrapperCapture::DeviceMapping& map)
{
    if(!map.enabled || !map.HasAnyDestination())
    {
        return QStringLiteral("None — silent");
    }
    QStringList parts;
    for(const std::string& key : map.controllers)
    {
        parts << ControllerShortLabel(key);
    }
    for(GameWrapperCapture::TargetDevice t : map.ListedSpatialTargets())
    {
        parts << SpatialShortName(t);
    }
    if(parts.isEmpty())
    {
        return QStringLiteral("None — silent");
    }
    if(parts.size() > 3)
    {
        return QStringLiteral("%1 +%2 more").arg(parts.mid(0, 2).join(QStringLiteral(", "))).arg(parts.size() - 2);
    }
    return parts.join(QStringLiteral(", "));
}

QString DescribeHue(float r, float g, float b)
{
    const float mx = std::max({r, g, b});
    if(mx < 0.04f)
    {
        return QStringLiteral("black");
    }
    const float mn = std::min({r, g, b});
    const float sat = (mx > 1e-4f) ? ((mx - mn) / mx) : 0.0f;
    if(sat < 0.18f)
    {
        if(mx > 0.85f)
        {
            return QStringLiteral("white");
        }
        if(mx > 0.45f)
        {
            return QStringLiteral("grey");
        }
        return QStringLiteral("dim");
    }
    if(r >= g && r >= b)
    {
        if(g > 0.45f * r && b < 0.35f * r)
        {
            return QStringLiteral("orange");
        }
        if(g > 0.55f * r)
        {
            return QStringLiteral("yellow");
        }
        return QStringLiteral("red");
    }
    if(g >= r && g >= b)
    {
        if(b > 0.45f * g && r < 0.35f * g)
        {
            return QStringLiteral("cyan");
        }
        return QStringLiteral("green");
    }
    if(r > 0.45f * b && g < 0.35f * b)
    {
        return QStringLiteral("magenta");
    }
    return QStringLiteral("blue");
}

ChannelLook AnalyzeChannel(const GameLightingBridge::DeviceSample& sample)
{
    ChannelLook look;
    if(!sample.active)
    {
        look.label = QStringLiteral("idle");
        look.swatch = QColor(20, 20, 20);
        return look;
    }

    double ar = 0, ag = 0, ab = 0;
    int lit = 0;
    const int rows = sample.has_grid ? (int)sample.grid_rows : 1;
    const int cols = sample.has_grid ? (int)sample.grid_cols : 1;
    const int cells = std::max(1, rows * cols);

    auto accumulate = [&](float r, float g, float b) {
        if(r + g + b < 0.02f)
        {
            return;
        }
        ar += r;
        ag += g;
        ab += b;
        ++lit;
    };

    if(sample.has_grid && rows > 0 && cols > 0)
    {
        for(int i = 0; i < cells; ++i)
        {
            const float r = sample.grid_rgb[(size_t)i * 3u + 0] / 255.0f;
            const float g = sample.grid_rgb[(size_t)i * 3u + 1] / 255.0f;
            const float b = sample.grid_rgb[(size_t)i * 3u + 2] / 255.0f;
            accumulate(r, g, b);
        }
    }
    else
    {
        accumulate(sample.r, sample.g, sample.b);
    }

    look.lit = lit;
    if(lit <= 0)
    {
        look.label = QStringLiteral("off / black");
        look.swatch = QColor(12, 12, 12);
        return look;
    }

    look.mean_r = (float)(ar / lit);
    look.mean_g = (float)(ag / lit);
    look.mean_b = (float)(ab / lit);
    look.swatch = QColor((int)std::lround(look.mean_r * 255.0f),
                         (int)std::lround(look.mean_g * 255.0f),
                         (int)std::lround(look.mean_b * 255.0f));

    if(sample.has_grid && lit > 1)
    {
        double vr = 0, vg = 0, vb = 0;
        for(int i = 0; i < cells; ++i)
        {
            const float r = sample.grid_rgb[(size_t)i * 3u + 0] / 255.0f;
            const float g = sample.grid_rgb[(size_t)i * 3u + 1] / 255.0f;
            const float b = sample.grid_rgb[(size_t)i * 3u + 2] / 255.0f;
            if(r + g + b < 0.02f)
            {
                continue;
            }
            vr += (r - look.mean_r) * (r - look.mean_r);
            vg += (g - look.mean_g) * (g - look.mean_g);
            vb += (b - look.mean_b) * (b - look.mean_b);
        }
        look.variance = (float)std::sqrt((vr + vg + vb) / (double)lit);
    }

    const QString hue = DescribeHue(look.mean_r, look.mean_g, look.mean_b);
    const bool big_grid = sample.has_grid && cells >= 20;
    if(big_grid && look.variance > 0.12f)
    {
        look.label = QStringLiteral("anim/%1").arg(hue);
    }
    else if(big_grid)
    {
        look.label = QStringLiteral("wash/%1").arg(hue);
    }
    else if(sample.has_grid && cells > 1)
    {
        look.label = QStringLiteral("strip/%1").arg(hue);
    }
    else
    {
        look.label = QStringLiteral("solid/%1").arg(hue);
    }
    return look;
}

} // namespace

GameWrapperCaptureEffect3D::GameWrapperCaptureEffect3D(QWidget* parent)
    : SpatialEffect3D(parent)
{
    effect_intensity = 100;
    effect_sharpness = 100;
    /* EndSession on catalogued exe exit — no always-on gw_session_watch required for clear. */
    session_monitor_ = new GameWrapperSessionMonitor(this);
    session_monitor_->start(500);
}

GameWrapperCaptureEffect3D::~GameWrapperCaptureEffect3D()
{
    if(session_monitor_)
        session_monitor_->stop();
    if(cs2_gsi_)
        cs2_gsi_->Stop();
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


void GameWrapperCaptureEffect3D::SetupCustomUI(QWidget* parent)
{
    QWidget* root = new QWidget(parent);
    panel_ui_ = std::make_unique<Ui::GameWrapperCapturePanel>();
    panel_ui_->setupUi(root);

    banner_ = new GameWrapperBanner(panel_ui_->bannerHost);
    if(QVBoxLayout* bl = qobject_cast<QVBoxLayout*>(panel_ui_->bannerHost->layout()))
        bl->addWidget(banner_);
    else
    {
        auto* bl2 = new QVBoxLayout(panel_ui_->bannerHost);
        bl2->setContentsMargins(0, 0, 0, 0);
        bl2->addWidget(banner_);
    }

    status_card_ = panel_ui_->statusCard;
    mode_stack_ = panel_ui_->modeStack;
    logitech_page_ = panel_ui_->logitechPage;
    razer_page_ = panel_ui_->razerPage;
    wash_page_ = panel_ui_->washPage;
    MountPreferredSystemRow(root);

    /* Hub idle card — body label from Designer. */
    {
        PluginCard* hub_card = new PluginCard(panel_ui_->hubCardHost);
        hub_card->setTitle(QStringLiteral("Idle"));
        hub_card->setSubtitle(QStringLiteral("Waiting for a wrapped game"));
        hub_card->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);
        if(panel_ui_->hubPageLayout)
            panel_ui_->hubPageLayout->removeWidget(panel_ui_->hubBodyLabel);
        panel_ui_->hubBodyLabel->setParent(hub_card);
        hub_card->body()->addWidget(panel_ui_->hubBodyLabel);
        auto* host_l = new QVBoxLayout(panel_ui_->hubCardHost);
        host_l->setContentsMargins(0, 0, 0, 0);
        host_l->addWidget(hub_card);
    }

    MountAmbxLane(panel_ui_->ambxLiveHost);
    ambx_lights_section_ = new PluginCardSection(QStringLiteral("Lights"), panel_ui_->ambxLightsHost);
    ambx_lights_section_->addHelp(
        QStringLiteral("Auto follows each light's place around the Spatial Anchor. "
                       "Pin a zone to override, or turn a light off for amBX games."));
    ambx_lights_section_->setSummary(QStringLiteral("Auto follows room place; pin overrides"));
    {
        auto* lights_l = new QVBoxLayout(panel_ui_->ambxLightsHost);
        lights_l->setContentsMargins(0, 0, 0, 0);
        lights_l->addWidget(ambx_lights_section_);
    }
    ambx_pins_host_ = new QWidget(ambx_lights_section_);
    ambx_pins_layout_ = new QVBoxLayout(ambx_pins_host_);
    ambx_pins_layout_->setContentsMargins(0, 0, 0, 0);
    ambx_pins_layout_->setSpacing(4);
    ambx_lights_section_->body()->addWidget(ambx_pins_host_);
    RebuildAmbxPinRows();
    MountAmbxSetup(panel_ui_->ambxBridgeHost);
    MountSemanticWashLane(panel_ui_->washLiveHost);
    MountCs2GsiCard(panel_ui_->washLiveHost);
    cs2_gsi_ = new Cs2GsiListener(this);
    {
        QString err;
        if(!cs2_gsi_->Start(Cs2GsiListener::kDefaultPort, &err) && cs2_gsi_status_)
        {
            cs2_gsi_status_->setText(QStringLiteral("CS2 GSI listen failed: %1").arg(err));
        }
        connect(cs2_gsi_, &Cs2GsiListener::statusChanged, this,
                &GameWrapperCaptureEffect3D::RefreshCs2GsiStatus);
        RefreshCs2GsiStatus();
    }

    GameWrapperCapture::Settings& s = capture_settings_;
    map_ui_ = std::make_unique<Ui::GameWrapperMapControls>();
    map_controls_ = new QWidget();
    map_ui_->setupUi(map_controls_);

    PluginCardSection* channels_sec =
        new PluginCardSection(QStringLiteral("Channels"), map_controls_);
    channels_sec->addHelp(
        QStringLiteral("Each game channel shows its live look. Assign placed controllers "
                       "(and optional room bands) under → controllers. Unassigned = silent."));
    channels_sec->setSummary(QStringLiteral("Live look and destinations"));
    if(map_ui_->mapLayout)
    {
        map_ui_->mapLayout->insertWidget(0, channels_sec);
        map_ui_->mapLayout->removeWidget(map_ui_->channelsHost);
        map_ui_->channelsHost->setParent(channels_sec);
        channels_sec->body()->addWidget(map_ui_->channelsHost);
        map_ui_->mapLayout->removeWidget(map_ui_->maxBlendCheck);
        map_ui_->maxBlendCheck->setParent(channels_sec);
        channels_sec->body()->addWidget(map_ui_->maxBlendCheck);
    }
    BuildChannelRows(map_ui_->channelsHost, map_ui_->channelsHostLayout);

    max_blend_check_ = map_ui_->maxBlendCheck;
    max_blend_check_->setChecked(s.max_blend);
    QObject::connect(max_blend_check_, &QCheckBox::toggled, this, [this, &s](bool on) {
        s.max_blend = on;
        if(!s.active_game.empty())
            s.game_profiles[s.active_game] = s.devices;
        emit ParametersChanged();
    });

    PluginCard* profile_card = new PluginCard(map_controls_);
    profile_card->setTitle(QStringLiteral("Game profile"));
    profile_card->setSubtitle(QStringLiteral("Per-game channel → controller maps"));
    profile_card->setStatus(QStringLiteral("Auto"), PluginTheme::Status::Active);
    if(map_ui_->mapLayout)
    {
        map_ui_->mapLayout->removeWidget(map_ui_->profileBody);
        map_ui_->profileBody->setParent(profile_card);
        profile_card->body()->addWidget(map_ui_->profileBody);
        map_ui_->mapLayout->addWidget(profile_card);
    }

    active_game_label_ = map_ui_->activeGameLabel;
    profile_games_combo_ = map_ui_->profileGamesCombo;
    template_btn_ = map_ui_->templateButton;
    template_menu_ = new QMenu(template_btn_);
    template_btn_->setMenu(template_menu_);
    RebuildTemplateMenu();

    auto persist = [this]() {
        if(!capture_settings_.active_game.empty())
            capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
        RefreshProfileGamesCombo();
        emit ParametersChanged();
    };
    QObject::connect(map_ui_->saveButton, &QPushButton::clicked, root, persist);
    QShortcut* save_shortcut = new QShortcut(QKeySequence::Save, root);
    save_shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(save_shortcut, &QShortcut::activated, root, persist);
    QObject::connect(map_ui_->copyButton, &QPushButton::clicked, root, [this, persist]() {
        if(!profile_games_combo_)
            return;
        const QString key = profile_games_combo_->currentData().toString();
        if(key.isEmpty())
            return;
        const std::map<std::string, GameWrapperCapture::DeviceMapArray>::iterator it =
            capture_settings_.game_profiles.find(key.toStdString());
        if(it == capture_settings_.game_profiles.end())
            return;
        capture_settings_.devices = it->second;
        RefreshMapRowWidgets();
        persist();
    });
    QObject::connect(map_ui_->resetButton, &QPushButton::clicked, root, [this, persist]() {
        GameWrapperCapture::ApplyPresetDefault(capture_settings_);
        RefreshMapRowWidgets();
        persist();
    });

    QMenu* profile_ctx = new QMenu(profile_card);
    profile_ctx->addAction(QStringLiteral("Save"), root, persist);
    profile_ctx->addAction(QStringLiteral("Copy from selected"), map_ui_->copyButton, &QPushButton::click);
    profile_ctx->addAction(QStringLiteral("Reset"), map_ui_->resetButton, &QPushButton::click);
    profile_ctx->addAction(QStringLiteral("Template…"), template_btn_, [this]() {
        if(template_btn_ && template_btn_->isVisible() && template_menu_)
            template_btn_->showMenu();
    });
    profile_card->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(profile_card, &QWidget::customContextMenuRequested, profile_card,
                     [profile_card, profile_ctx](const QPoint& p) {
                         profile_ctx->popup(profile_card->mapToGlobal(p));
                     });

    RefreshProfileGamesCombo();

    {
        bool any_dest = false;
        for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
        {
            if(capture_settings_.devices[i].HasAnyDestination())
            {
                any_dest = true;
                break;
            }
        }
        if(!any_dest)
            GameWrapperCapture::BindIdentityControllers(capture_settings_.devices);
        else
            GameWrapperCapture::MigrateLegacyTypeTargets(capture_settings_.devices);
    }

    status_timer_ = new QTimer(root);
    status_timer_->setInterval(100);
    connect(status_timer_, &QTimer::timeout, this, &GameWrapperCaptureEffect3D::RefreshStatusLabel);
    status_timer_->start();

    GameWrapperCapture::PublishPreferredSystems(capture_settings_);
    RefreshPreferredSystemCombo();
    ApplyFeedMode(GameWrapperCapture::FeedMode::Hub);
    feed_mode_ready_ = true;
    RefreshStatusLabel();

    AddWidgetToParent(root, parent);
}


void GameWrapperCaptureEffect3D::RefreshDestButtonFor(std::uint8_t channel)
{
    if(channel >= GameLightingFormat::kDeviceCount)
    {
        return;
    }
    QToolButton* btn = channel_rows_[channel].dest_btn;
    if(!btn)
    {
        return;
    }
    const GameWrapperCapture::DeviceMapping& map = capture_settings_.devices[channel];
    const QString summary = TargetsSummary(map);
    btn->setText(summary);
    btn->setToolTip(
        QStringLiteral("Assign placed controllers (and optional room bands) to this game channel.\n"
                       "Unassigned = silent. Current: %1\n"
                       "Mouse: open menu · Keyboard: Space/Enter · Menu: right-click")
            .arg(summary));
    if(channel_rows_[channel].row)
        channel_rows_[channel].row->setSubtitle(summary);
}


void GameWrapperCaptureEffect3D::RebuildDestMenu(std::uint8_t channel)
{
    if(channel >= GameLightingFormat::kDeviceCount)
    {
        return;
    }
    ChannelRow& row = channel_rows_[channel];
    if(!row.dest_btn)
    {
        return;
    }
    GameWrapperCapture::DeviceMapping& m = capture_settings_.devices[channel];
    /* Expand legacy type bits once the scene list is available. */
    GameWrapperCapture::MigrateLegacyTypeTargets(capture_settings_.devices);

    QMenu* menu = row.dest_btn->menu();
    if(!menu)
    {
        menu = new QMenu(row.dest_btn);
        row.dest_btn->setMenu(menu);
    }
    menu->clear();
    QAction* clear_act = menu->addAction(QStringLiteral("Clear all"));
    QObject::connect(clear_act, &QAction::triggered, this, [this, channel]() {
        capture_settings_.devices[channel].ClearDestinations();
        if(!capture_settings_.active_game.empty())
        {
            capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
        }
        RebuildDestMenu(channel);
        emit ParametersChanged();
    });
    menu->addSeparator();

    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    const std::vector<std::unique_ptr<ControllerTransform>>* list =
        provider ? provider->controllers() : nullptr;
    if(!list || list->empty())
    {
        QAction* empty = menu->addAction(QStringLiteral("No lights placed in the room yet"));
        empty->setEnabled(false);
    }
    else
    {
        QMenu* ctrl_menu = menu->addMenu(QStringLiteral("Controllers"));
        for(std::size_t ti = 0; ti < list->size(); ++ti)
        {
            const ControllerTransform* ctrl = (*list)[ti].get();
            const std::string key = GameWrapperCapture::AmbxPinKey(ctrl);
            if(key.empty())
            {
                continue;
            }
            const QString label =
                ControllerDisplay::FormatControllerTransformLabel(ctrl, static_cast<int>(ti));
            QAction* act = ctrl_menu->addAction(label);
            act->setCheckable(true);
            act->setChecked(m.HasController(key));
            QObject::connect(act, &QAction::toggled, this, [this, channel, key](bool on) {
                capture_settings_.devices[channel].SetController(key, on);
                if(!capture_settings_.active_game.empty())
                {
                    capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
                }
                RefreshDestButtonFor(channel);
                emit ParametersChanged();
            });
        }
    }

    QMenu* spatial_menu = menu->addMenu(QStringLiteral("Room bands"));
    for(const SpatialDestInfo& d : kSpatialDestinations)
    {
        QAction* act = spatial_menu->addAction(QString::fromUtf8(d.label));
        act->setCheckable(true);
        act->setChecked(m.HasTarget(d.target));
        const GameWrapperCapture::TargetDevice dest = d.target;
        QObject::connect(act, &QAction::toggled, this, [this, channel, dest](bool on) {
            capture_settings_.devices[channel].SetTarget(dest, on);
            if(!capture_settings_.active_game.empty())
            {
                capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
            }
            RefreshDestButtonFor(channel);
            emit ParametersChanged();
        });
    }
    RefreshDestButtonFor(channel);
}


void GameWrapperCaptureEffect3D::RefreshProfileGamesCombo()
{
    if(active_game_label_)
    {
        const QString game = capture_settings_.active_game.empty()
                                 ? QStringLiteral("—")
                                 : QString::fromStdString(capture_settings_.active_game);
        active_game_label_->setText(QStringLiteral("Active: %1").arg(game));
    }
    if(!profile_games_combo_)
    {
        return;
    }
    const QString previous = profile_games_combo_->currentData().toString();
    QSignalBlocker block(profile_games_combo_);
    profile_games_combo_->clear();
    for(const std::pair<const std::string, GameWrapperCapture::DeviceMapArray>& kv : capture_settings_.game_profiles)
    {
        profile_games_combo_->addItem(QString::fromStdString(kv.first), QString::fromStdString(kv.first));
    }
    int idx = profile_games_combo_->findData(previous);
    if(idx < 0 && !capture_settings_.active_game.empty())
    {
        idx = profile_games_combo_->findData(QString::fromStdString(capture_settings_.active_game));
    }
    if(idx >= 0)
    {
        profile_games_combo_->setCurrentIndex(idx);
    }
    RefreshPreferredSystemCombo();
}

void GameWrapperCaptureEffect3D::MountPreferredSystemRow(QWidget* root)
{
    if(!root || preferred_system_row_)
        return;
    QVBoxLayout* root_l = qobject_cast<QVBoxLayout*>(root->layout());
    if(!root_l)
        return;

    preferred_system_row_ = new QWidget(root);
    preferred_system_row_->setObjectName(QStringLiteral("preferredSystemRow"));
    auto* row = new QHBoxLayout(preferred_system_row_);
    row->setContentsMargins(0, 0, 0, 4);
    row->setSpacing(8);

    preferred_system_label_ = new QLabel(QStringLiteral("Lighting system"), preferred_system_row_);
    preferred_system_label_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    preferred_system_label_->setBuddy(nullptr);

    preferred_system_combo_ = new QComboBox(preferred_system_row_);
    preferred_system_combo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    preferred_system_combo_->setAccessibleName(QStringLiteral("Preferred lighting system"));
    preferred_system_combo_->setToolTip(
        QStringLiteral("When a game can speak more than one lighting SDK, pick which GW01 feed "
                       "wins the room.\n"
                       "Mouse: choose in the list. Keyboard: Tab here, arrows, Enter.\n"
                       "Menu: right-click for the same choices."));
    struct Opt
    {
        const char* id;
        const char* label;
    };
    static const Opt kOpts[] = {
        {"auto", "Auto (sticky handover)"},
        {"chroma", "Razer Chroma"},
        {"ambx", "amBX"},
        {"logitech", "Logitech Lightsync"},
        {"lightfx", "LightFX"},
        {"icue", "iCUE / CgSDK"},
        {"gamesense", "GameSense / CS2 GSI"},
        {"msi", "MSI Ambient Link"},
    };
    for(const Opt& o : kOpts)
        preferred_system_combo_->addItem(QString::fromUtf8(o.label), QString::fromUtf8(o.id));

    preferred_system_label_->setBuddy(preferred_system_combo_);
    row->addWidget(preferred_system_label_);
    row->addWidget(preferred_system_combo_, 1);

    /* Insert under the status card (index 1 is statusCard in Designer). */
    int insert_at = 2;
    for(int i = 0; i < root_l->count(); ++i)
    {
        if(QLayoutItem* it = root_l->itemAt(i))
        {
            if(it->widget() == status_card_)
            {
                insert_at = i + 1;
                break;
            }
        }
    }
    root_l->insertWidget(insert_at, preferred_system_row_);

    connect(preferred_system_combo_, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        if(!preferred_system_combo_)
            return;
        ApplyPreferredSystemId(preferred_system_combo_->currentData().toString());
    });

    QMenu* ctx = new QMenu(preferred_system_row_);
    for(const Opt& o : kOpts)
    {
        QAction* act = ctx->addAction(QString::fromUtf8(o.label));
        const QString id = QString::fromUtf8(o.id);
        connect(act, &QAction::triggered, this, [this, id]() { ApplyPreferredSystemId(id); });
    }
    preferred_system_row_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(preferred_system_row_, &QWidget::customContextMenuRequested, this,
            [this, ctx](const QPoint& p) {
                if(preferred_system_row_)
                    ctx->exec(preferred_system_row_->mapToGlobal(p));
            });
    preferred_system_combo_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(preferred_system_combo_, &QWidget::customContextMenuRequested, this,
            [this, ctx](const QPoint& p) {
                if(preferred_system_combo_)
                    ctx->exec(preferred_system_combo_->mapToGlobal(p));
            });

    auto* sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+L")), preferred_system_row_);
    sc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(sc, &QShortcut::activated, this, [this]() {
        if(preferred_system_combo_)
            preferred_system_combo_->setFocus(Qt::ShortcutFocusReason);
    });

    RefreshPreferredSystemCombo();
}

void GameWrapperCaptureEffect3D::ApplyPreferredSystemId(const QString& system_id)
{
    const std::string key = GameWrapperCapture::PreferredGameKey(capture_settings_.active_game);
    if(key.empty())
        return;
    const std::string id =
        GameWrapperCapture::NormalizePreferredSystemId(system_id.toStdString());
    if(id == "auto")
        capture_settings_.preferred_system.erase(key);
    else
        capture_settings_.preferred_system[key] = id;
    GameWrapperCapture::PublishPreferredSystems(capture_settings_);
    RefreshPreferredSystemCombo();
    emit ParametersChanged();
}

void GameWrapperCaptureEffect3D::RefreshPreferredSystemCombo()
{
    if(!preferred_system_combo_)
        return;
    const std::string key = GameWrapperCapture::PreferredGameKey(capture_settings_.active_game);
    const QString id = QString::fromStdString(
        GameWrapperCapture::PreferredSystemForGame(capture_settings_,
                                                   key.empty() ? capture_settings_.active_game : key));
    const int idx = preferred_system_combo_->findData(id);
    QSignalBlocker block(preferred_system_combo_);
    preferred_system_combo_->setCurrentIndex(idx >= 0 ? idx : 0);
    const bool enable = !key.empty();
    preferred_system_combo_->setEnabled(enable);
    if(preferred_system_label_)
        preferred_system_label_->setEnabled(enable);
    if(preferred_system_row_)
    {
        preferred_system_row_->setToolTip(
            enable ? QStringLiteral("Preferred GW01 system for “%1”.")
                         .arg(QString::fromStdString(key))
                   : QStringLiteral("Launch a wrapped game (or pick a profile) to set a preferred system."));
    }
}


void GameWrapperCaptureEffect3D::RefreshMapRowWidgets()
{
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        ChannelRow& row = channel_rows_[i];
        if(row.enable)
        {
            QSignalBlocker block(row.enable);
            row.enable->setChecked(capture_settings_.devices[i].enabled);
        }
        RebuildDestMenu(i);
    }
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
        auto* l = new QVBoxLayout(h);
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
        auto* host_l = new QVBoxLayout(host);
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


void GameWrapperCaptureEffect3D::RefreshAmbxSetupStatus()
{
    if(!ambx_bridge_card_ || !ambx_chip_com_ || !ambx_chip_soft_ || !ambx_chip_watch_)
    {
        return;
    }
    /* Registry + disk checks — not every 100 ms status tick. */
    const long long now_ms = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count();
    static long long s_last_probe_ms = 0;
    static bool s_com = false;
    static bool s_soft = false;
    static bool s_watch = false;
    static bool s_test_shim = false;
    if(g_ambx_setup_force_probe || s_last_probe_ms == 0 || now_ms - s_last_probe_ms >= 2000)
    {
        g_ambx_setup_force_probe = false;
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

    /* Combo order: Auto, then clockwise from N, then Centre → compass cell. */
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

    ambx_status_ = new QLabel(ambx_live_card_);
    ambx_status_->setWordWrap(true);
    ambx_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    ambx_status_->setText(QStringLiteral("Waiting for an amBX game"));
    ambx_status_->setToolTip(
        QStringLiteral("Three radars = Top / Mid / Bottom of the amBX 9×3 cube from your seat."));
    ambx_live_card_->body()->addWidget(ambx_status_);

    auto* host_l = new QVBoxLayout(host);
    host_l->setContentsMargins(0, 0, 0, 0);
    host_l->addWidget(ambx_live_card_);
}


void GameWrapperCaptureEffect3D::BuildChannelRows(QWidget* channels_host, QVBoxLayout* body)
{
    if(!channels_host || !body)
        return;

    GameWrapperCapture::Settings& s = capture_settings_;
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        ChannelRow& ch = channel_rows_[i];
        if(ch.row)
            continue;

        const GameLightingFormat::DeviceId id = static_cast<GameLightingFormat::DeviceId>(i);
        GameWrapperCapture::DeviceMapping& m = s.devices[i];
        const QString name = QString::fromUtf8(GameLightingFormat::DeviceName(id));

        Ui::GameWrapperChannelCard form;
        QWidget* form_root = new QWidget(channels_host);
        form.setupUi(form_root);

        ch.row = new PluginCard(channels_host);
        ch.row->setTitle(name);
        ch.row->setSubtitle(QStringLiteral("→ controllers"));
        ch.row->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);
        ch.row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        ch.enable = new QCheckBox(QStringLiteral("On"), ch.row);
        ch.enable->setChecked(m.enabled);
        ch.enable->setAccessibleName(QStringLiteral("Enable game %1 channel").arg(name));
        if(id == GameLightingFormat::DeviceId::ChromaLink)
        {
            ch.enable->setToolTip(
                QStringLiteral(
                    "Chroma Link: five virtual LEDs (CL1–CL5) for 3rd-party Chroma strips/cases/"
                    "lights — not whole-room. Off by default; enable and assign LED-strip / case / "
                    "light controllers under → controllers. CL1 is the base colour on all linked "
                    "LEDs; CL2–CL5 are optional motion overlays."));
        }
        else
        {
            ch.enable->setToolTip(QStringLiteral("Include this game channel from the feed."));
        }
        ch.row->setHeaderWidget(ch.enable);

        if(form.outerLayout)
            form.outerLayout->removeWidget(form.bodyContent);
        form.bodyContent->setParent(ch.row);
        ch.row->body()->addWidget(form.bodyContent);

        ch.swatch = new ChannelColorSwatch(form.swatchHost);
        {
            auto* sl = new QVBoxLayout(form.swatchHost);
            sl->setContentsMargins(0, 0, 0, 0);
            sl->addWidget(ch.swatch);
        }
        ch.text = form.lookText;
        ch.matrix = new ChromaGridPreview(form.matrixHost);
        ch.matrix->setFixedHeight(28);
        ch.matrix->setMaximumHeight(28);
        {
            auto* ml = new QVBoxLayout(form.matrixHost);
            ml->setContentsMargins(0, 0, 0, 0);
            ml->addWidget(ch.matrix);
        }
        ch.dest_btn = form.destButton;
        ch.dest_btn->setAccessibleName(QStringLiteral("%1 controllers").arg(name));
        ch.dest_btn->setMenu(new QMenu(ch.dest_btn));

        form_root->deleteLater();

        QObject::connect(ch.enable, &QCheckBox::toggled, channels_host, [this, &s, &m, i](bool on) {
            m.enabled = on;
            if(!s.active_game.empty())
                s.game_profiles[s.active_game] = s.devices;
            RefreshDestButtonFor(i);
            emit ParametersChanged();
        });

        QMenu* map_ctx = new QMenu(ch.row);
        map_ctx->addAction(QStringLiteral("Toggle enable"), ch.enable, &QCheckBox::click);
        map_ctx->addAction(QStringLiteral("Edit controllers…"), this, [btn = ch.dest_btn]() {
            if(btn)
                btn->showMenu();
        });
        map_ctx->addAction(QStringLiteral("Clear controllers"), this, [this, i]() {
            capture_settings_.devices[i].ClearDestinations();
            if(!capture_settings_.active_game.empty())
                capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
            RebuildDestMenu(i);
            emit ParametersChanged();
        });
        ch.row->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(ch.row, &QWidget::customContextMenuRequested, ch.row,
                         [row = ch.row, map_ctx](const QPoint& p) {
                             map_ctx->popup(row->mapToGlobal(p));
                         });

        body->addWidget(ch.row);
        RebuildDestMenu(i);
    }
}


void GameWrapperCaptureEffect3D::MountSemanticWashLane(QWidget* host)
{
    if(!host || wash_live_card_)
        return;

    wash_live_card_ = new PluginCard(host);
    wash_live_card_->setTitle(QStringLiteral("Wash"));
    wash_live_card_->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);
    wash_live_card_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    wash_swatch_ = new ChromaGridPreview(wash_live_card_);
    wash_swatch_->setFixedHeight(48);
    wash_live_card_->body()->addWidget(wash_swatch_);

    wash_status_ = new QLabel(wash_live_card_);
    wash_status_->setWordWrap(true);
    wash_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    wash_live_card_->body()->addWidget(wash_status_);

    ApplySemanticWashCopy(GameWrapperCapture::FeedMode::LightFx);

    QVBoxLayout* host_l = qobject_cast<QVBoxLayout*>(host->layout());
    if(!host_l)
    {
        host_l = new QVBoxLayout(host);
        host_l->setContentsMargins(0, 0, 0, 0);
        host_l->setSpacing(8);
    }
    host_l->addWidget(wash_live_card_);
}

void GameWrapperCaptureEffect3D::MountCs2GsiCard(QWidget* host)
{
    if(!host || cs2_gsi_card_)
        return;

    cs2_gsi_card_ = new PluginCard(host);
    cs2_gsi_card_->setTitle(QStringLiteral("CS2 GSI"));
    cs2_gsi_card_->setSubtitle(
        QStringLiteral("In-plugin listener — no Python bridge. Install cfg once, then play."));
    cs2_gsi_card_->setStatus(QStringLiteral("Off"), PluginTheme::Status::Off);
    cs2_gsi_card_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    cs2_gsi_status_ = new QLabel(cs2_gsi_card_);
    cs2_gsi_status_->setWordWrap(true);
    cs2_gsi_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    cs2_gsi_status_->setText(QStringLiteral("Starting listener…"));
    cs2_gsi_card_->body()->addWidget(cs2_gsi_status_);

    auto* row = new QHBoxLayout();
    row->setSpacing(8);
    cs2_install_btn_ = new QPushButton(QStringLiteral("Install CS2 cfg"), cs2_gsi_card_);
    cs2_install_btn_->setAccessibleName(QStringLiteral("Install CS2 GSI cfg"));
    cs2_install_btn_->setToolTip(
        QStringLiteral("Write gamestate_integration_openrgb.cfg into CS2's cfg folder "
                       "(mouse, Enter when focused, or card menu). Restart CS2 after install."));
    cs2_uninstall_btn_ = new QPushButton(QStringLiteral("Remove cfg"), cs2_gsi_card_);
    cs2_uninstall_btn_->setAccessibleName(QStringLiteral("Remove CS2 GSI cfg"));
    cs2_uninstall_btn_->setToolTip(
        QStringLiteral("Remove the OpenRGB GSI cfg from CS2 (mouse, Enter, or card menu)."));
    row->addWidget(cs2_install_btn_);
    row->addWidget(cs2_uninstall_btn_);
    row->addStretch(1);
    cs2_gsi_card_->body()->addLayout(row);

    connect(cs2_install_btn_, &QPushButton::clicked, this, &GameWrapperCaptureEffect3D::InstallCs2GsiCfg);
    connect(cs2_uninstall_btn_, &QPushButton::clicked, this, &GameWrapperCaptureEffect3D::UninstallCs2GsiCfg);

    QMenu* ctx = new QMenu(cs2_gsi_card_);
    ctx->addAction(QStringLiteral("Install CS2 cfg"), this, &GameWrapperCaptureEffect3D::InstallCs2GsiCfg);
    ctx->addAction(QStringLiteral("Remove cfg"), this, &GameWrapperCaptureEffect3D::UninstallCs2GsiCfg);
    cs2_gsi_card_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(cs2_gsi_card_, &QWidget::customContextMenuRequested, this, [this, ctx](const QPoint& p) {
        if(cs2_gsi_card_)
            ctx->exec(cs2_gsi_card_->mapToGlobal(p));
    });
    auto* install_sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+G")), cs2_gsi_card_);
    install_sc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(install_sc, &QShortcut::activated, this, &GameWrapperCaptureEffect3D::InstallCs2GsiCfg);

    QVBoxLayout* host_l = qobject_cast<QVBoxLayout*>(host->layout());
    if(!host_l)
    {
        host_l = new QVBoxLayout(host);
        host_l->setContentsMargins(0, 0, 0, 0);
        host_l->setSpacing(8);
    }
    host_l->addWidget(cs2_gsi_card_);
}

void GameWrapperCaptureEffect3D::RefreshCs2GsiStatus()
{
    if(!cs2_gsi_card_ || !cs2_gsi_)
        return;
    const bool on = cs2_gsi_->isListening();
    cs2_gsi_card_->setStatus(on ? QStringLiteral("Listening") : QStringLiteral("Off"),
                             on ? PluginTheme::Status::Active : PluginTheme::Status::Off);
    if(cs2_gsi_status_)
        cs2_gsi_status_->setText(cs2_gsi_->statusLine());
}

void GameWrapperCaptureEffect3D::InstallCs2GsiCfg()
{
    const quint16 port = cs2_gsi_ ? cs2_gsi_->port() : Cs2GsiListener::kDefaultPort;
    QString dir = Cs2GsiListener::FindCs2CfgDir();
    QString err;
    if(dir.isEmpty())
    {
        QMessageBox::warning(
            this,
            QStringLiteral("CS2 GSI"),
            QStringLiteral("Could not find CS2's cfg folder. Install CS2 via Steam, or copy "
                           "gamestate_integration_openrgb.cfg into "
                           "…/Counter-Strike Global Offensive/game/csgo/cfg manually."));
        return;
    }
    if(!Cs2GsiListener::InstallCfg(dir, port, &err))
    {
        QMessageBox::warning(this, QStringLiteral("CS2 GSI"), err);
        return;
    }
    QMessageBox::information(
        this,
        QStringLiteral("CS2 GSI"),
        QStringLiteral("Installed into:\n%1\n\nRestart CS2 if it was already running. "
                       "Keep Game wrapper capture on — the plugin listens on 127.0.0.1:%2.")
            .arg(QDir(dir).filePath(QString::fromLatin1(Cs2GsiListener::kCfgFileName)))
            .arg(port));
    RefreshCs2GsiStatus();
}

void GameWrapperCaptureEffect3D::UninstallCs2GsiCfg()
{
    QString dir = Cs2GsiListener::FindCs2CfgDir();
    QString err;
    if(dir.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("CS2 GSI"),
                                 QStringLiteral("CS2 cfg folder not found — nothing to remove."));
        return;
    }
    if(!Cs2GsiListener::UninstallCfg(dir, &err))
    {
        QMessageBox::warning(this, QStringLiteral("CS2 GSI"), err);
        return;
    }
    QMessageBox::information(this, QStringLiteral("CS2 GSI"),
                             QStringLiteral("Removed OpenRGB GSI cfg from:\n%1").arg(dir));
}

void GameWrapperCaptureEffect3D::ApplySemanticWashCopy(GameWrapperCapture::FeedMode mode)
{
    const GameWrapperCapture::FeedMode key =
        GameWrapperCapture::IsSemanticWashMode(mode) ? mode : GameWrapperCapture::FeedMode::LightFx;
    const GameWrapperCapture::SemanticWashCopy& copy = GameWrapperCapture::SemanticWashCopyFor(key);
    if(wash_live_card_)
    {
        wash_live_card_->setTitle(QString::fromUtf8(copy.channel_title));
        wash_live_card_->setSubtitle(QString::fromUtf8(copy.live_subtitle));
    }
    if(wash_swatch_)
        wash_swatch_->setToolTip(QString::fromUtf8(copy.swatch_tip));
    if(wash_status_ && !GameWrapperCapture::IsSemanticWashMode(mode))
    {
        wash_status_->setText(QString::fromUtf8(copy.waiting));
        wash_status_->setToolTip(QString::fromUtf8(copy.waiting_tip));
    }
}


void GameWrapperCaptureEffect3D::PlaceMapControlsOn(QWidget* page)
{
    if(!map_controls_ || !page)
        return;
    QVBoxLayout* page_l = qobject_cast<QVBoxLayout*>(page->layout());
    if(!page_l)
        return;
    if(map_controls_->parentWidget() == page)
        return;
    if(QWidget* old = map_controls_->parentWidget())
    {
        if(QVBoxLayout* old_l = qobject_cast<QVBoxLayout*>(old->layout()))
            old_l->removeWidget(map_controls_);
    }
    /* Drop trailing stretches only — keep vendor widgets (e.g. wash live card). */
    while(page_l->count() > 0)
    {
        QLayoutItem* tail = page_l->itemAt(page_l->count() - 1);
        if(!tail || !tail->spacerItem())
            break;
        delete page_l->takeAt(page_l->count() - 1);
    }
    page_l->addWidget(map_controls_, 1);
}


void GameWrapperCaptureEffect3D::ApplyFeedMode(GameWrapperCapture::FeedMode mode)
{
    last_feed_mode_ = mode;

    const bool ambx = mode == GameWrapperCapture::FeedMode::Ambx;
    const bool logi = mode == GameWrapperCapture::FeedMode::Logitech;
    const bool razer = mode == GameWrapperCapture::FeedMode::Razer;
    const bool semantic = GameWrapperCapture::IsSemanticWashMode(mode);
    const bool mapped = logi || razer || semantic;

    if(mode_stack_)
    {
        int page = 0;
        if(ambx)
            page = 1;
        else if(logi)
        {
            PlaceMapControlsOn(logitech_page_);
            page = 2;
        }
        else if(razer)
        {
            PlaceMapControlsOn(razer_page_);
            page = 3;
        }
        else if(semantic)
        {
            PlaceMapControlsOn(wash_page_);
            page = 4;
        }
        mode_stack_->setCurrentIndex(page);
    }

    ApplySemanticWashCopy(mode);

    if(template_btn_)
        template_btn_->setVisible(mapped);

    /* LightFX / iCUE / GameSense: only Keyboard slot is the Wash/Cue/Event channel. */
    const size_t kb_ch = static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard);
    const GameWrapperCapture::SemanticWashCopy& wash_copy =
        GameWrapperCapture::SemanticWashCopyFor(semantic ? mode : GameWrapperCapture::FeedMode::LightFx);
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        ChannelRow& ch = channel_rows_[i];
        if(!ch.row)
            continue;
        const bool show = !semantic || i == kb_ch;
        ch.row->setVisible(show);
        if(semantic && i == kb_ch)
        {
            ch.row->setTitle(QString::fromUtf8(wash_copy.channel_title));
            ch.row->setSubtitle(QString::fromUtf8(wash_copy.channel_subtitle));
            if(ch.enable)
            {
                ch.enable->setAccessibleName(QString::fromUtf8(wash_copy.enable_a11y));
                ch.enable->setToolTip(QString::fromUtf8(wash_copy.enable_tip));
            }
        }
        else if(!semantic && i == kb_ch)
        {
            ch.row->setTitle(QString::fromUtf8(
                GameLightingFormat::DeviceName(GameLightingFormat::DeviceId::Keyboard)));
            if(ch.enable)
            {
                ch.enable->setAccessibleName(QStringLiteral("Enable game Keyboard channel"));
                ch.enable->setToolTip(QStringLiteral("Include this game channel from the feed."));
            }
        }
    }

    if(status_card_)
    {
        if(ambx)
            status_card_->setModeHint(
                QStringLiteral("amBX: room LEDs follow compass from your seat. Pin or dim under Lights."));
        else if(semantic)
            status_card_->setModeHint(QString::fromUtf8(wash_copy.mode_hint));
        else if(logi)
            status_card_->setModeHint(
                QStringLiteral("Logitech: each channel shows live look and assigned controllers."));
        else if(razer)
            status_card_->setModeHint(
                QStringLiteral("Razer Chroma: each channel shows live look and assigned controllers."));
        else
            status_card_->setModeHint(
                QStringLiteral("Start a wrapped game — only that wrapper’s panel appears."));
    }

    RebuildTemplateMenu();

    if(ambx)
    {
        g_ambx_setup_force_probe = true;
        RefreshAmbxSetupStatus();
    }
}


void GameWrapperCaptureEffect3D::RebuildTemplateMenu()
{
    if(!template_menu_)
    {
        return;
    }
    template_menu_->clear();
    const bool logi = last_feed_mode_ == GameWrapperCapture::FeedMode::Logitech;
    const bool razer = last_feed_mode_ == GameWrapperCapture::FeedMode::Razer;
    const bool semantic = GameWrapperCapture::IsSemanticWashMode(last_feed_mode_);
    const bool hub = last_feed_mode_ == GameWrapperCapture::FeedMode::Hub;
    if(!logi && !razer && !semantic && !hub)
    {
        return;
    }
    const auto refresh = [this]() {
        RefreshProfileGamesCombo();
        RefreshMapRowWidgets();
        emit ParametersChanged();
    };
    if(!semantic)
    {
        template_menu_->addAction(QStringLiteral("Identity (KB / Mouse / Headset)"), this, [this, refresh]() {
            GameWrapperCapture::ApplyPresetDefault(capture_settings_);
            refresh();
        });
    }
    if(hub)
    {
        return;
    }
    const QString kb_room =
        semantic ? QString::fromUtf8(
                       GameWrapperCapture::SemanticWashCopyFor(last_feed_mode_).template_whole_room)
                 : QStringLiteral("Keyboard → whole room");
    template_menu_->addAction(kb_room, this, [this, refresh]() {
        GameWrapperCapture::ApplyPresetKeyboardWholeRoom(capture_settings_);
        refresh();
    });
    if(!semantic)
    {
        template_menu_->addAction(QStringLiteral("All channels → whole room"), this, [this, refresh]() {
            GameWrapperCapture::ApplyPresetAllWholeRoom(capture_settings_);
            refresh();
        });
    }
}


void GameWrapperCaptureEffect3D::RefreshStatusLabel()
{
    RefreshCs2GsiStatus();

    if(!status_card_)
    {
        return;
    }

    unsigned int valid = 0, err = 0;
    std::string stats_source;
    {
        unsigned int total = 0;
        GameLightingBridge::GetStats(total, valid, err, stats_source);
        (void)total;
    }

    const bool connected = GameLightingBridge::IsConnected();
    const GameLightingBridge::LightingSnapshot snap = GameLightingBridge::GetSnapshot();
    const std::string prev_game = capture_settings_.active_game;

    /* Session lifecycle:
     *   Idle     — bridge empty (pkt 13 / never started) → Hub, no banner residue
     *   In-game  — snapshot has a source (live packets or Chroma mid-game hold)
     *   Pending  — new vendor knocking during the short sticky handover window
     * Game close must ClearSnapshot; we do not keep the last vendor page after exit. */
    const bool session_active =
        !snap.source.empty() && (snap.has_devices || snap.has_ambx_aux);
    const bool feed_live = connected && session_active;

    const GameWrapperCapture::FeedMode snap_mode =
        GameWrapperCapture::DetectFeedMode(session_active ? snap.source : std::string{});
    const GameWrapperCapture::FeedMode pending_mode =
        GameWrapperCapture::DetectFeedMode(stats_source);
    const bool pending_other =
        pending_mode != GameWrapperCapture::FeedMode::Hub && pending_mode != snap_mode;

    std::string mode_source;
    if(session_active)
    {
        banner_last_source_ = snap.source;
        mode_source = pending_other ? stats_source : snap.source;
    }
    else if(pending_other)
    {
        banner_last_source_ = stats_source;
        mode_source = stats_source;
    }
    else
    {
        banner_last_source_.clear();
        mode_source.clear();
    }

    const std::string profile_source = mode_source;
    if(!profile_source.empty())
    {
        const GameLightingBridge::LightingSnapshot* seed =
            (session_active && profile_source == snap.source) ? &snap : nullptr;
        GameWrapperCapture::SyncActiveGameProfile(capture_settings_, profile_source, seed);
        if(capture_settings_.active_game != prev_game)
        {
            RefreshProfileGamesCombo();
            RefreshMapRowWidgets();
        }
    }

    const QString game = capture_settings_.active_game.empty()
                             ? QStringLiteral("—")
                             : QString::fromStdString(capture_settings_.active_game);

    if(banner_)
    {
        const QString src = QString::fromStdString(banner_last_source_);
        const QString system = src.isEmpty()
                                   ? QString()
                                   : QString::fromUtf8(GameWrapperCapture::VendorSystemLabel(banner_last_source_));
        banner_->setGame(system, GameArtLookup::ExeFromSource(src), feed_live);
    }

    const GameWrapperCapture::FeedMode feed_mode = GameWrapperCapture::DetectFeedMode(mode_source);
    if(feed_mode_ready_ && feed_mode != last_feed_mode_)
    {
        const bool leaving_game = last_feed_mode_ != GameWrapperCapture::FeedMode::Hub;
        ApplyFeedMode(feed_mode);
        if(feed_mode == GameWrapperCapture::FeedMode::Hub && leaving_game)
        {
            last_feed_rgb_.clear();
            if(wash_swatch_)
                wash_swatch_->clear();
            if(wash_live_card_)
                wash_live_card_->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);
            ApplySemanticWashCopy(GameWrapperCapture::FeedMode::Hub);
            {
                GameLightingBridge::DeviceSample empty;
                for(int band = 0; band < 3; ++band)
                {
                    if(ambx_compass_[band])
                        ambx_compass_[band]->setFromCube(empty, band);
                }
            }
            if(ambx_live_card_)
                ambx_live_card_->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);
            if(ambx_status_)
                ambx_status_->setText(QStringLiteral("Waiting for an amBX game"));
            emit ParametersChanged(); /* blank room LEDs on clean exit → idle */
        }
    }

    const bool ambx_live = feed_mode == GameWrapperCapture::FeedMode::Ambx;
    const bool semantic_live = GameWrapperCapture::IsSemanticWashMode(feed_mode);
    const bool cube_live = ambx_live; /* 9×3 seat radar — amBX only */
    if(ambx_live)
    {
        RefreshAmbxSetupStatus();
        RebuildAmbxPinRows();
    }

    {
        const char* vendor_c = GameWrapperCapture::VendorSystemLabel(mode_source);
        const QString vendor = (vendor_c && vendor_c[0]) ? QString::fromUtf8(vendor_c) : QString();
        const QString feed = !session_active && !pending_other ? QStringLiteral("idle")
                             : feed_live                       ? QStringLiteral("live")
                             : session_active                  ? QStringLiteral("hold")
                                                               : QStringLiteral("start");
        const QString exe = GameArtLookup::ExeFromSource(
            QString::fromUtf8(mode_source.c_str(), (int)mode_source.size()));
        QString game_name = exe;
        if(!exe.isEmpty())
        {
            const GameArtLookup::GameInfo& info = GameArtLookup::Lookup(exe);
            if(!info.name.isEmpty())
                game_name = info.name;
        }
        else if(game != QLatin1String("—"))
        {
            game_name = game;
        }
        status_card_->setState(feed, vendor, game_name, valid, err);
    }

    const GameLightingBridge::DeviceSample& kb_sample =
        snap.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
    {
        GameLightingBridge::DeviceSample empty;
        for(int band = 0; band < 3; ++band)
        {
            if(!ambx_compass_[band])
                continue;
            if(ambx_live)
                ambx_compass_[band]->setFromCube(kb_sample, band);
            else
                ambx_compass_[band]->setFromCube(empty, band);
        }
    }
    if(ambx_live_card_)
    {
        ambx_live_card_->setStatus(ambx_live ? QStringLiteral("Live") : QStringLiteral("Idle"),
                                   ambx_live ? PluginTheme::Status::Active : PluginTheme::Status::Off);
    }
    if(wash_swatch_)
    {
        if(semantic_live)
            wash_swatch_->setFromSample(kb_sample);
        else
            wash_swatch_->clear();
    }
    /* Live cube: push room when the 9×3 changes; blank room when the cube goes inactive. */
    const bool cube_has_grid =
        cube_live && kb_sample.active && kb_sample.has_grid && kb_sample.grid_rgb.size() >= 27u * 3u;
    const bool semantic_has_colour = semantic_live && kb_sample.active;
    if(cube_has_grid)
    {
        const std::size_t nbytes = 27u * 3u;
        if(last_feed_rgb_.size() != nbytes
           || std::memcmp(last_feed_rgb_.data(), kb_sample.grid_rgb.data(), nbytes) != 0)
        {
            last_feed_rgb_.assign(kb_sample.grid_rgb.begin(), kb_sample.grid_rgb.begin() + (std::ptrdiff_t)nbytes);
            emit ParametersChanged();
        }
    }
    else if(semantic_has_colour)
    {
        const std::uint8_t rgb[3] = {
            (std::uint8_t)std::lround(std::clamp(kb_sample.r, 0.f, 1.f) * 255.f),
            (std::uint8_t)std::lround(std::clamp(kb_sample.g, 0.f, 1.f) * 255.f),
            (std::uint8_t)std::lround(std::clamp(kb_sample.b, 0.f, 1.f) * 255.f)};
        if(kb_sample.has_grid && kb_sample.grid_rgb.size() >= 3u)
        {
            if(last_feed_rgb_.size() != kb_sample.grid_rgb.size()
               || std::memcmp(last_feed_rgb_.data(), kb_sample.grid_rgb.data(),
                              kb_sample.grid_rgb.size()) != 0)
            {
                last_feed_rgb_.assign(kb_sample.grid_rgb.begin(), kb_sample.grid_rgb.end());
                emit ParametersChanged();
            }
        }
        else if(last_feed_rgb_.size() != 3u || last_feed_rgb_[0] != rgb[0] || last_feed_rgb_[1] != rgb[1]
                || last_feed_rgb_[2] != rgb[2])
        {
            last_feed_rgb_.assign(rgb, rgb + 3);
            emit ParametersChanged();
        }
    }
    else if(!last_feed_rgb_.empty())
    {
        last_feed_rgb_.clear();
        emit ParametersChanged();
    }
    if(ambx_status_)
    {
        if(ambx_live)
        {
            const ChannelLook look = AnalyzeChannel(kb_sample);
            QString line = kb_sample.active
                               ? QStringLiteral("Top/Mid/Bottom %1 → room").arg(look.label)
                               : QStringLiteral("Cube idle");
            if(snap.has_ambx_aux)
            {
                float fmax = 0.f, rmax = 0.f;
                std::uint8_t wave = 0;
                for(int i = 0; i < 9; ++i)
                {
                    fmax = std::max(fmax, snap.ambx_fan[(size_t)i]);
                    if(snap.ambx_rumble[(size_t)i] >= rmax)
                    {
                        rmax = snap.ambx_rumble[(size_t)i];
                        if(snap.has_ambx_waveforms)
                            wave = snap.ambx_rumble_wave[(size_t)i];
                    }
                }
                line += QStringLiteral(" · fan %.0f%% · rumble %.0f%%").arg(fmax * 100.f).arg(rmax * 100.f);
                if(snap.has_ambx_waveforms && wave != 0)
                {
                    const char* wn = "";
                    switch(wave)
                    {
                        case 1: wn = "hit"; break;
                        case 2: wn = "thud"; break;
                        case 3: wn = "explosion"; break;
                        case 4: wn = "shot"; break;
                        case 5: wn = "road"; break;
                        case 6: wn = "soft"; break;
                        case 7: wn = "hard"; break;
                        default: wn = "other"; break;
                    }
                    line += QStringLiteral(" (%1)").arg(QLatin1String(wn));
                }
            }
            if(ambx_status_->text() != line)
            {
                ambx_status_->setText(line);
                ambx_status_->setToolTip(line);
            }
        }
        else if(ambx_status_->text() != QStringLiteral("Waiting for an amBX game"))
        {
            ambx_status_->setText(QStringLiteral("Waiting for an amBX game"));
            ambx_status_->setToolTip(QStringLiteral("Live amBX cube → room radar from your seat."));
        }
    }

    const GameWrapperCapture::SemanticWashCopy& wash_copy =
        GameWrapperCapture::SemanticWashCopyFor(
            semantic_live ? feed_mode : GameWrapperCapture::FeedMode::LightFx);
    if(wash_live_card_)
    {
        wash_live_card_->setStatus(semantic_live ? QStringLiteral("Live") : QStringLiteral("Idle"),
                                   semantic_live ? PluginTheme::Status::Active
                                                 : PluginTheme::Status::Off);
    }
    if(wash_status_)
    {
        if(semantic_live)
        {
            const ChannelLook look = AnalyzeChannel(kb_sample);
            const GameWrapperCapture::DeviceMapping& cue_map =
                capture_settings_.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
            const QString dest = cue_map.HasAnyDestination()
                                     ? QStringLiteral("mapped")
                                     : QStringLiteral("no destinations");
            const QString kind = QString::fromUtf8(wash_copy.channel_title);
            QString line;
            QString tip = QStringLiteral("Assign controllers or room bands on the %1 card (or Template).")
                              .arg(kind);
            if(feed_mode == GameWrapperCapture::FeedMode::Icue && snap.semantic_cue.present)
            {
                const auto& cue = snap.semantic_cue;
                const QString winner = cue.winner.empty()
                                           ? QStringLiteral("(none)")
                                           : QString::fromUtf8(cue.winner.c_str(), (int)cue.winner.size());
                const char* kind_s = "none";
                if(cue.winner_kind == static_cast<std::uint8_t>(GameLightingFormat::SemanticCueKind::State))
                    kind_s = "state";
                else if(cue.winner_kind == static_cast<std::uint8_t>(GameLightingFormat::SemanticCueKind::Event))
                    kind_s = "event";
                line = QStringLiteral("%1 %2 · %3 p%4 · %5 · %6")
                           .arg(kind, winner, QLatin1String(kind_s))
                           .arg(cue.winner_priority)
                           .arg(look.label, dest);
                if(!cue.game.empty())
                    tip = QStringLiteral(
                             "CgSDK game=%1 · %2 active · CgCueMap look (or wash fallback) → Cue destinations.")
                              .arg(QString::fromUtf8(cue.game.c_str(), (int)cue.game.size()))
                              .arg(cue.actives.size());
                else
                    tip = QStringLiteral("%1 active cues · CgCueMap / wash → Cue destinations.")
                              .arg(cue.actives.size());
            }
            else
            {
                line = kb_sample.active ? QStringLiteral("%1 %2 · %3").arg(kind, look.label, dest)
                                        : QStringLiteral("%1 idle").arg(kind);
            }
            if(wash_status_->text() != line)
            {
                wash_status_->setText(line);
                wash_status_->setToolTip(tip);
            }
        }
        else
        {
            const QString waiting = QString::fromUtf8(wash_copy.waiting);
            if(wash_status_->text() != waiting)
            {
                wash_status_->setText(waiting);
                wash_status_->setToolTip(QString::fromUtf8(wash_copy.waiting_tip));
            }
        }
    }

    /* Channel rows: Logi/Razer all slots; wash modes Keyboard only. */
    if(ambx_live)
        return;

    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        ChannelRow& ch = channel_rows_[i];
        if(!ch.text || !ch.swatch)
            continue;
        if(semantic_live && i != static_cast<std::uint8_t>(GameLightingFormat::DeviceId::Keyboard))
            continue;

        const GameLightingFormat::DeviceId id = static_cast<GameLightingFormat::DeviceId>(i);
        const GameWrapperCapture::DeviceMapping& map = capture_settings_.devices[i];
        const GameLightingBridge::DeviceSample& sample =
            semantic_live ? kb_sample : snap.devices[i];
        ChannelLook look = AnalyzeChannel(sample);

        if(ch.row)
        {
            ch.row->setEnabled(true);
            if(semantic_live && id == GameLightingFormat::DeviceId::Keyboard)
                ch.row->setTitle(QString::fromUtf8(wash_copy.channel_title));
            ch.row->setStatus(sample.active ? QStringLiteral("Live") : QStringLiteral("Idle"),
                             sample.active ? PluginTheme::Status::Active : PluginTheme::Status::Off);
        }
        if(ch.enable)
        {
            QSignalBlocker block(ch.enable);
            ch.enable->setText(QStringLiteral("On"));
        }

        const int cells = sample.has_grid ? (int)sample.grid_rows * (int)sample.grid_cols : 0;
        if(sample.active && sample.has_grid && cells >= 20)
        {
            if(look.variance > 0.16f)
                ch.anim_latch = true;
            else if(look.variance < 0.08f)
                ch.anim_latch = false;
            const QString hue = DescribeHue(look.mean_r, look.mean_g, look.mean_b);
            look.label = ch.anim_latch ? QStringLiteral("anim/%1").arg(hue)
                                       : QStringLiteral("wash/%1").arg(hue);
        }

        QString grid;
        if(sample.active && sample.has_grid)
            grid = QStringLiteral("%1×%2").arg(sample.grid_rows).arg(sample.grid_cols);
        else if(sample.active)
            grid = QStringLiteral("1×1");
        else
            grid = QStringLiteral("—");

        const QString name =
            (semantic_live && id == GameLightingFormat::DeviceId::Keyboard)
                ? QString::fromUtf8(wash_copy.channel_title)
                : QString::fromUtf8(GameLightingFormat::DeviceName(id));
        const QString line = sample.active
                                 ? QStringLiteral("%1 %2").arg(grid, look.label)
                                 : QStringLiteral("idle");
        if(line != ch.last_line)
        {
            ch.last_line = line;
            ch.text->setText(line);
            if(ch.row)
                ch.row->setSubtitle(TargetsSummary(map));
            ch.text->setToolTip(
                QStringLiteral("%1 %2 → %3\nlit %4  var %5")
                    .arg(name, line, TargetsSummary(map))
                    .arg(look.lit)
                    .arg(look.variance, 0, 'f', 3));
        }

        if(ch.swatch)
            ch.swatch->setColor(look.swatch);
        if(ch.matrix)
            ch.matrix->setFromSample(sample);
    }
}

