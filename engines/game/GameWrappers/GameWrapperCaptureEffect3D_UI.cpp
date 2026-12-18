// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCaptureEffect3D.h"
#include "GameWrapperCaptureWidgets.h"
#include "GameArtLookup.h"
#include "Game/GameLightingBridge.h"
#include "Game/GameLightingFormat.h"
#include "EffectUiRows.h"
#include "EffectSliderRow.h"
#include "EffectCollapsibleSection.h"
#include "ControllerDisplayUtils.h"
#include "LEDPosition3D.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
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
    QVBoxLayout* layout = new QVBoxLayout(root);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    banner_ = new GameWrapperBanner(root);
    layout->addWidget(banner_);

    status_label_ = new QLabel(root);
    status_label_->setWordWrap(true);
    status_label_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    status_label_->setToolTip(QStringLiteral("SDK feed status (updates live)."));
    layout->addWidget(status_label_);

    GameWrapperCapture::Settings& s = capture_settings_;

    mode_stack_ = new QStackedWidget(root);
    layout->addWidget(mode_stack_, 1);

    QWidget* hub_page = new QWidget(mode_stack_);
    QVBoxLayout* hub_l = new QVBoxLayout(hub_page);
    hub_l->setContentsMargins(0, 4, 0, 4);
    hub_l->setSpacing(4);
    QLabel* hub_title = new QLabel(QStringLiteral("Idle — waiting for a game"), hub_page);
    {
        QFont hf = hub_title->font();
        hf.setBold(true);
        hub_title->setFont(hf);
    }
    hub_l->addWidget(hub_title);
    QLabel* hub_body = new QLabel(
        QStringLiteral(
            "Nothing is driving the room. Launch a wrapped game — the panel switches to that "
            "vendor and lights follow. When the game exits, everything clears and this idle "
            "page returns.\n"
            "• Razer / Logitech — each channel shows live look; assign placed controllers\n"
            "• LightFX — room wash preview\n"
            "• amBX — compass + pins"),
        hub_page);
    hub_body->setWordWrap(true);
    hub_l->addWidget(hub_body);
    hub_l->addStretch(1);
    mode_stack_->addWidget(hub_page);

    QWidget* ambx_page = new QWidget(mode_stack_);
    QVBoxLayout* ambx_l = new QVBoxLayout(ambx_page);
    ambx_l->setContentsMargins(0, 0, 0, 0);
    ambx_l->setSpacing(4);
    if(EffectCollapsibleSection* wrap = EffectUiRows::AppendCollapsibleSection(
           ambx_l,
           QStringLiteral("amBX wrapper"),
           QStringLiteral("Thin interpreter: games keep talking amBX; we send the cube to OpenRGB. "
                          "Install the bridge once (elevated), then pin lights under amBX devices."),
           true))
    {
        EnsureAmbxSetup(ambx_page, wrap->bodyLayout());
    }
    if(EffectCollapsibleSection* devices = EffectUiRows::AppendCollapsibleSection(
           ambx_l,
           QStringLiteral("amBX devices"),
           QStringLiteral("Lights follow where you placed them in the room. Pin one to a zone "
                          "(like moving an amBX light to a spot), leave it out, or dim it."),
           true))
    {
        QVBoxLayout* pins_body = devices->bodyLayout();
        QLabel* hint = new QLabel(
            QStringLiteral("Auto = by position round the Spatial Anchor. Pin a light to one zone "
                           "to override, untick to keep it out of amBX games."),
            ambx_page);
        hint->setWordWrap(true);
        pins_body->addWidget(hint);
        ambx_pins_host_ = new QWidget(ambx_page);
        ambx_pins_layout_ = new QVBoxLayout(ambx_pins_host_);
        ambx_pins_layout_->setContentsMargins(0, 0, 0, 0);
        ambx_pins_layout_->setSpacing(2);
        pins_body->addWidget(ambx_pins_host_);
        RebuildAmbxPinRows();
    }
    if(EffectCollapsibleSection* live = EffectUiRows::AppendCollapsibleSection(
           ambx_l,
           QStringLiteral("Live feed (amBX)"),
           QStringLiteral("amBX room compass — N is the front wall from your seat."),
           true))
    {
        EnsureAmbxLane(ambx_page, live->bodyLayout());
        if(ambx_lane_)
            ambx_lane_->show();
    }
    ambx_l->addStretch(1);
    mode_stack_->addWidget(ambx_page);

    auto make_heading_page = [this](const QString& title) {
        QWidget* page = new QWidget(mode_stack_);
        QVBoxLayout* page_l = new QVBoxLayout(page);
        page_l->setContentsMargins(0, 0, 0, 0);
        page_l->setSpacing(4);
        QLabel* heading = new QLabel(title, page);
        {
            QFont hf = heading->font();
            hf.setBold(true);
            heading->setFont(hf);
        }
        page_l->addWidget(heading);
        page_l->addStretch(1);
        mode_stack_->addWidget(page);
        return page;
    };
    logitech_page_ = make_heading_page(QStringLiteral("Logitech Lightsync"));
    razer_page_ = make_heading_page(QStringLiteral("Razer Chroma"));
    lightfx_page_ = make_heading_page(QStringLiteral("LightFX"));
    if(QVBoxLayout* lfx_l = qobject_cast<QVBoxLayout*>(lightfx_page_->layout()))
    {
        if(EffectCollapsibleSection* wash = EffectUiRows::AppendCollapsibleSection(
               lfx_l,
               QStringLiteral("Live wash"),
               QStringLiteral("Front-plane LightFX cube on the room radar (no channel map)."),
               true))
        {
            EnsureLightFxLane(lightfx_page_, wash->bodyLayout());
        }
    }

    map_controls_ = new QWidget();
    QVBoxLayout* map_l = new QVBoxLayout(map_controls_);
    map_l->setContentsMargins(0, 0, 0, 0);
    map_l->setSpacing(4);

    QLabel* channels_caption = new QLabel(
        QStringLiteral("Each game channel: live look and where it plays."), map_controls_);
    channels_caption->setWordWrap(true);
    map_l->addWidget(channels_caption);

    BuildChannelRows(map_controls_, map_l);

    max_blend_check_ = new QCheckBox(QStringLiteral("Max-blend overlapping controllers"), map_controls_);
    max_blend_check_->setChecked(s.max_blend);
    max_blend_check_->setToolTip(
        QStringLiteral("When two channels hit the same LED, keep the brighter colour."));
    map_l->addWidget(max_blend_check_);
    QObject::connect(max_blend_check_, &QCheckBox::toggled, this, [this, &s](bool on) {
        s.max_blend = on;
        if(!s.active_game.empty())
            s.game_profiles[s.active_game] = s.devices;
        emit ParametersChanged();
    });

    if(QVBoxLayout* profile_body = EffectUiRows::AppendCollapsibleSectionBody(
           map_l,
           QStringLiteral("Game profile"),
           QStringLiteral("Per-game channel→controller maps. Auto-switches with the live shim source."),
           true))
    {
        active_game_label_ = new QLabel(profile_body->parentWidget());
        active_game_label_->setWordWrap(false);
        active_game_label_->setText(QStringLiteral("Active: —"));
        active_game_label_->setToolTip(QStringLiteral("Live game exe driving the current map."));
        profile_body->addWidget(active_game_label_);

        QHBoxLayout* copy_row = new QHBoxLayout();
        copy_row->setContentsMargins(0, 0, 0, 0);
        QLabel* copy_caption = new QLabel(QStringLiteral("Saved games"), profile_body->parentWidget());
        copy_caption->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        profile_games_combo_ = new QComboBox(profile_body->parentWidget());
        profile_games_combo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        profile_games_combo_->setToolTip(
            QStringLiteral("Saved per-game maps. Select one then Copy to load it onto the active game."));
        profile_games_combo_->setAccessibleName(QStringLiteral("Saved game profiles"));
        copy_row->addWidget(copy_caption);
        copy_row->addWidget(profile_games_combo_, 1);
        profile_body->addLayout(copy_row);

        QHBoxLayout* btn_row = new QHBoxLayout();
        btn_row->setContentsMargins(0, 0, 0, 0);
        QPushButton* save_btn = new QPushButton(QStringLiteral("Save"), profile_body->parentWidget());
        save_btn->setToolTip(QStringLiteral("Save current map under the active game (also Ctrl+S)."));
        save_btn->setAccessibleName(QStringLiteral("Save game profile"));
        QPushButton* copy_btn = new QPushButton(QStringLiteral("Copy"), profile_body->parentWidget());
        copy_btn->setToolTip(QStringLiteral("Copy the selected saved game map onto the active game."));
        copy_btn->setAccessibleName(QStringLiteral("Copy profile onto active game"));
        QPushButton* reset_btn = new QPushButton(QStringLiteral("Reset"), profile_body->parentWidget());
        reset_btn->setToolTip(
            QStringLiteral("Reset active game: bind each channel to matching placed controllers by type."));
        reset_btn->setAccessibleName(QStringLiteral("Reset game profile"));
        template_btn_ = new QToolButton(profile_body->parentWidget());
        template_btn_->setText(QStringLiteral("Template"));
        template_btn_->setPopupMode(QToolButton::InstantPopup);
        template_btn_->setToolTip(QStringLiteral("Apply a starter template for the current vendor."));
        template_btn_->setAccessibleName(QStringLiteral("Apply profile template"));
        template_menu_ = new QMenu(template_btn_);
        template_btn_->setMenu(template_menu_);
        RebuildTemplateMenu();
        btn_row->addWidget(save_btn);
        btn_row->addWidget(copy_btn);
        btn_row->addWidget(reset_btn);
        btn_row->addWidget(template_btn_);
        profile_body->addLayout(btn_row);

        auto persist = [this]() {
            if(!capture_settings_.active_game.empty())
                capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
            RefreshProfileGamesCombo();
            emit ParametersChanged();
        };
        QObject::connect(save_btn, &QPushButton::clicked, root, persist);
        QShortcut* save_shortcut = new QShortcut(QKeySequence::Save, root);
        save_shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        QObject::connect(save_shortcut, &QShortcut::activated, root, persist);
        QObject::connect(copy_btn, &QPushButton::clicked, root, [this, persist]() {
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
        QObject::connect(reset_btn, &QPushButton::clicked, root, [this, persist]() {
            GameWrapperCapture::ApplyPresetDefault(capture_settings_);
            RefreshMapRowWidgets();
            persist();
        });

        QMenu* profile_ctx = new QMenu(map_controls_);
        profile_ctx->addAction(QStringLiteral("Save"), root, persist);
        profile_ctx->addAction(QStringLiteral("Copy from selected"), copy_btn, &QPushButton::click);
        profile_ctx->addAction(QStringLiteral("Reset"), reset_btn, &QPushButton::click);
        profile_ctx->addAction(QStringLiteral("Template…"), template_btn_, [this]() {
            if(template_btn_ && template_btn_->isVisible() && template_menu_)
                template_btn_->showMenu();
        });
        map_controls_->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(map_controls_, &QWidget::customContextMenuRequested, map_controls_,
                         [this, profile_ctx](const QPoint& p) {
                             profile_ctx->popup(map_controls_->mapToGlobal(p));
                         });

        RefreshProfileGamesCombo();
    }

    /* Fresh effect / empty destinations → bind placed controllers by OpenRGB type. */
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
        {
            GameWrapperCapture::BindIdentityControllers(capture_settings_.devices);
        }
        else
        {
            GameWrapperCapture::MigrateLegacyTypeTargets(capture_settings_.devices);
        }
    }

    status_timer_ = new QTimer(root);
    status_timer_->setInterval(100);
    connect(status_timer_, &QTimer::timeout, this, &GameWrapperCaptureEffect3D::RefreshStatusLabel);
    status_timer_->start();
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


void GameWrapperCaptureEffect3D::EnsureAmbxSetup(QWidget* root, QVBoxLayout* body)
{
    if(!root || !body || ambx_setup_)
    {
        return;
    }
    ambx_setup_ = new QWidget(root);
    ambx_setup_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    QVBoxLayout* col = new QVBoxLayout(ambx_setup_);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(4);

    ambx_setup_status_ = new QLabel(ambx_setup_);
    ambx_setup_status_->setWordWrap(true);
    ambx_setup_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    ambx_setup_status_->setToolTip(
        QStringLiteral("Bridge pieces under %LOCALAPPDATA%\\OpenRGB\\ambx and CamBXCOM registration. "
                       "Mouse / keyboard / menu share the same actions below."));
    col->addWidget(ambx_setup_status_);

    QHBoxLayout* btn_row = new QHBoxLayout();
    btn_row->setContentsMargins(0, 0, 0, 0);
    QPushButton* open_btn = new QPushButton(QStringLiteral("Open folder"), ambx_setup_);
    open_btn->setToolTip(
        QStringLiteral("Open the amBX bridge folder (mouse). Keyboard: Tab then Enter. Menu: right-click."));
    open_btn->setAccessibleName(QStringLiteral("Open amBX bridge folder"));
    QPushButton* copy_btn = new QPushButton(QStringLiteral("Copy install"), ambx_setup_);
    copy_btn->setToolTip(
        QStringLiteral("Copy the elevated install_ambx_bridge.ps1 command (run from the repo). "
                       "Keyboard: Tab then Enter. Menu: right-click."));
    copy_btn->setAccessibleName(QStringLiteral("Copy amBX bridge install command"));
    btn_row->addWidget(open_btn);
    btn_row->addWidget(copy_btn);
    col->addLayout(btn_row);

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

    QObject::connect(open_btn, &QPushButton::clicked, ambx_setup_, open_folder);
    QObject::connect(copy_btn, &QPushButton::clicked, ambx_setup_, copy_install);

    ambx_setup_->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(ambx_setup_, &QWidget::customContextMenuRequested, ambx_setup_, [this, open_folder, copy_install](const QPoint& pos) {
        QMenu menu(ambx_setup_);
        menu.addAction(QStringLiteral("Open bridge folder"), ambx_setup_, open_folder);
        menu.addAction(QStringLiteral("Copy install command"), ambx_setup_, copy_install);
        menu.exec(ambx_setup_->mapToGlobal(pos));
    });

    QShortcut* folder_sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+A")), ambx_setup_);
    folder_sc->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(folder_sc, &QShortcut::activated, ambx_setup_, open_folder);

    body->addWidget(ambx_setup_);
    RefreshAmbxSetupStatus();
}


void GameWrapperCaptureEffect3D::RefreshAmbxSetupStatus()
{
    if(!ambx_setup_status_)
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
    const bool live =
        GameWrapperCapture::DetectFeedMode(GameLightingBridge::GetSnapshot().source) ==
        GameWrapperCapture::FeedMode::Ambx;

    QStringList bits;
    bits << (s_com ? QStringLiteral("COM ready") : QStringLiteral("COM not installed"));
    bits << (s_soft ? QStringLiteral("soft capture") : QStringLiteral("no soft capture"));
    bits << (s_watch ? QStringLiteral("watcher") : QStringLiteral("no watcher"));
    bits << (s_test_shim ? QStringLiteral("Test Tool shim") : QStringLiteral("no Test Tool shim"));
    bits << (live ? QStringLiteral("feed live") : QStringLiteral("feed idle"));
    const QString line = QStringLiteral("Bridge: %1").arg(bits.join(QStringLiteral(" · ")));
    ambx_setup_status_->setToolTip(
        s_test_shim
            ? QStringLiteral("SDK Test Tool: run %LOCALAPPDATA%\\OpenRGB\\ambx\\Launch_amBX_TestTool.cmd "
                             "(not the Program Files copy). Pins under amBX devices once the feed is live.")
            : QStringLiteral("Bridge pieces under %LOCALAPPDATA%\\OpenRGB\\ambx and CamBXCOM registration. "
                             "Mouse / keyboard / menu share the same actions below."));
    if(ambx_setup_status_->text() != line)
    {
        ambx_setup_status_->setText(line);
    }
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
        ambx_pins_layout_->addWidget(new QLabel(QStringLiteral("No lights placed in the room yet."), ambx_pins_host_));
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

    int index = 0;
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

        QWidget* row = new QWidget(ambx_pins_host_);
        QVBoxLayout* col = new QVBoxLayout(row);
        col->setContentsMargins(0, 0, 0, 2);
        col->setSpacing(2);
        QHBoxLayout* head = new QHBoxLayout();
        head->setContentsMargins(0, 0, 0, 0);
        head->setSpacing(6);
        QCheckBox* use = new QCheckBox(row);
        use->setChecked(pin.enabled);
        use->setToolTip(QStringLiteral("Light this device in amBX games"));
        head->addWidget(use);
        QLabel* name = new QLabel(ControllerDisplay::FormatControllerTransformLabel(t.get(), my_index), row);
        name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        name->setToolTip(name->text());
        head->addWidget(name, 1);
        QComboBox* zone = new QComboBox(row);
        for(const ZoneOpt& z : kZones)
        {
            zone->addItem(QString::fromLatin1(z.label), z.cell);
        }
        zone->setCurrentIndex(std::max(0, zone->findData(pin.zone)));
        zone->setToolTip(QStringLiteral("Auto follows the light's room position; a zone pins it there."));
        head->addWidget(zone);
        col->addLayout(head);

        EffectSliderRow* bright = new EffectSliderRow(row);
        bright->setCaptionText(QStringLiteral("Bright:"));
        bright->setSuffix(QStringLiteral(" %"));
        bright->configure(0, 100, pin.brightness,
                          EffectSpinOverSliderTip(QStringLiteral("Brightness in amBX games")));
        col->addWidget(bright);
        zone->setEnabled(pin.enabled);
        bright->setEnabled(pin.enabled);

        auto apply = [this, key, use, zone, bright]() {
            GameWrapperCapture::AmbxPin p;
            p.enabled = use->isChecked();
            p.zone = zone->currentData().toInt();
            p.brightness = bright->spinBox() ? bright->spinBox()->value() : 100;
            zone->setEnabled(p.enabled);
            bright->setEnabled(p.enabled);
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
        ambx_pins_layout_->addWidget(row);
    }
}


void GameWrapperCaptureEffect3D::EnsureAmbxLane(QWidget* root, QVBoxLayout* body)
{
    if(!root || !body || ambx_lane_)
    {
        return;
    }
    ambx_lane_ = new QWidget(root);
    ambx_lane_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    QVBoxLayout* col = new QVBoxLayout(ambx_lane_);
    col->setContentsMargins(0, 2, 0, 4);
    col->setSpacing(4);

    ambx_status_ = new QLabel(ambx_lane_);
    ambx_status_->setWordWrap(false);
    ambx_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    ambx_status_->setText(QStringLiteral("amBX cube → —"));
    ambx_status_->setToolTip(QStringLiteral("Live amBX cube → room radar from your seat."));
    col->addWidget(ambx_status_);

    ambx_compass_ = new AmbxCompassPreview(ambx_lane_);
    col->addWidget(ambx_compass_);

    ambx_cube_grid_ = new ChromaGridPreview(ambx_lane_);
    ambx_cube_grid_->setFixedHeight(54);
    ambx_cube_grid_->setToolTip(
        QStringLiteral("Raw 9×3 amBX cube (3 height bands × 3 compass rows). Same feed as the room grid."));
    col->addWidget(ambx_cube_grid_);

    body->addWidget(ambx_lane_);
}


void GameWrapperCaptureEffect3D::BuildChannelRows(QWidget* root, QVBoxLayout* body)
{
    if(!root || !body)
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

        ch.row = new QWidget(root);
        ch.row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        QVBoxLayout* col = new QVBoxLayout(ch.row);
        col->setContentsMargins(0, 2, 0, 2);
        col->setSpacing(2);

        QWidget* head = new QWidget(ch.row);
        QHBoxLayout* head_l = new QHBoxLayout(head);
        head_l->setContentsMargins(0, 0, 0, 0);
        head_l->setSpacing(6);

        ch.enable = new QCheckBox(name, head);
        ch.enable->setChecked(m.enabled);
        ch.enable->setAccessibleName(QStringLiteral("Enable game %1 channel").arg(name));
        ch.enable->setToolTip(QStringLiteral("Include this game channel from the feed."));
        head_l->addWidget(ch.enable, 0, Qt::AlignVCenter);

        ch.swatch = new ChannelColorSwatch(head);
        head_l->addWidget(ch.swatch, 0, Qt::AlignVCenter);

        ch.text = new QLabel(head);
        ch.text->setWordWrap(false);
        ch.text->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        ch.text->setTextInteractionFlags(Qt::TextSelectableByMouse);
        ch.text->setToolTip(QStringLiteral("Live look for this channel."));
        head_l->addWidget(ch.text, 1);

        col->addWidget(head);

        ch.matrix = new ChromaGridPreview(ch.row);
        ch.matrix->setFixedHeight(28);
        ch.matrix->setMaximumHeight(28);
        col->addWidget(ch.matrix);

        QHBoxLayout* dest_row = new QHBoxLayout();
        dest_row->setContentsMargins(0, 0, 0, 0);
        QLabel* dest_caption = new QLabel(QStringLiteral("→ controllers"), ch.row);
        dest_caption->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        ch.dest_btn = new QToolButton(ch.row);
        ch.dest_btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        ch.dest_btn->setPopupMode(QToolButton::InstantPopup);
        ch.dest_btn->setToolButtonStyle(Qt::ToolButtonTextOnly);
        ch.dest_btn->setAccessibleName(QStringLiteral("%1 controllers").arg(name));
        ch.dest_btn->setMenu(new QMenu(ch.dest_btn));
        dest_row->addWidget(dest_caption);
        dest_row->addWidget(ch.dest_btn, 1);
        col->addLayout(dest_row);

        QObject::connect(ch.enable, &QCheckBox::toggled, root, [this, &s, &m, i](bool on) {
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


void GameWrapperCaptureEffect3D::EnsureLightFxLane(QWidget* root, QVBoxLayout* body)
{
    if(!root || !body || lightfx_lane_)
        return;
    lightfx_lane_ = new QWidget(root);
    QVBoxLayout* col = new QVBoxLayout(lightfx_lane_);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(2);
    lightfx_status_ = new QLabel(QStringLiteral("LightFX wash idle"), lightfx_lane_);
    lightfx_status_->setWordWrap(false);
    lightfx_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lightfx_status_->setToolTip(QStringLiteral("Live LightFX cube → room radar."));
    col->addWidget(lightfx_status_);
    lightfx_grid_ = new ChromaGridPreview(lightfx_lane_);
    lightfx_grid_->setFixedHeight(36);
    col->addWidget(lightfx_grid_);
    body->addWidget(lightfx_lane_);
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
    while(page_l->count() > 1)
    {
        QLayoutItem* item = page_l->takeAt(1);
        delete item;
    }
    page_l->addWidget(map_controls_, 1);
}


void GameWrapperCaptureEffect3D::ApplyFeedMode(GameWrapperCapture::FeedMode mode)
{
    last_feed_mode_ = mode;

    const bool ambx = mode == GameWrapperCapture::FeedMode::Ambx;
    const bool logi = mode == GameWrapperCapture::FeedMode::Logitech;
    const bool razer = mode == GameWrapperCapture::FeedMode::Razer;
    const bool lfx = mode == GameWrapperCapture::FeedMode::LightFx;
    const bool peripheral = logi || razer;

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
        else if(lfx)
            page = 4;
        mode_stack_->setCurrentIndex(page);
    }

    if(template_btn_)
        template_btn_->setVisible(peripheral);

    if(status_label_)
    {
        if(ambx)
            status_label_->setToolTip(
                QStringLiteral("amBX: room LEDs follow compass from your seat. Pin or dim under amBX devices."));
        else if(lfx)
            status_label_->setToolTip(
                QStringLiteral("LightFX: front-plane wash on the room radar (no channel map)."));
        else if(logi)
            status_label_->setToolTip(
                QStringLiteral("Logitech: each channel shows live look and assigned controllers."));
        else if(razer)
            status_label_->setToolTip(
                QStringLiteral("Razer Chroma: each channel shows live look and assigned controllers."));
        else
            status_label_->setToolTip(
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
    if(last_feed_mode_ != GameWrapperCapture::FeedMode::Logitech &&
       last_feed_mode_ != GameWrapperCapture::FeedMode::Razer &&
       last_feed_mode_ != GameWrapperCapture::FeedMode::Hub)
    {
        return;
    }
    const auto refresh = [this]() {
        RefreshProfileGamesCombo();
        RefreshMapRowWidgets();
        emit ParametersChanged();
    };
    template_menu_->addAction(QStringLiteral("Identity (match placed by type)"), this, [this, refresh]() {
        GameWrapperCapture::ApplyPresetDefault(capture_settings_);
        refresh();
    });
    if(last_feed_mode_ == GameWrapperCapture::FeedMode::Hub)
    {
        return;
    }
    template_menu_->addAction(QStringLiteral("Keyboard → whole room"), this, [this, refresh]() {
        GameWrapperCapture::ApplyPresetKeyboardWholeRoom(capture_settings_);
        refresh();
    });
    template_menu_->addAction(QStringLiteral("All channels → whole room"), this, [this, refresh]() {
        GameWrapperCapture::ApplyPresetAllWholeRoom(capture_settings_);
        refresh();
    });
}


void GameWrapperCaptureEffect3D::RefreshStatusLabel()
{
    if(!status_label_)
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
            if(lightfx_grid_)
                lightfx_grid_->clear();
            if(ambx_cube_grid_)
                ambx_cube_grid_->clear();
            if(ambx_compass_)
            {
                GameLightingBridge::DeviceSample empty;
                ambx_compass_->setFromCube(empty);
            }
            emit ParametersChanged(); /* blank room LEDs on clean exit → idle */
        }
    }

    const bool ambx_live = feed_mode == GameWrapperCapture::FeedMode::Ambx;
    const bool lfx_live = feed_mode == GameWrapperCapture::FeedMode::LightFx;
    const bool cube_live = ambx_live || lfx_live;
    if(ambx_live)
    {
        RefreshAmbxSetupStatus();
        RebuildAmbxPinRows();
    }

    {
        const char* vendor = GameWrapperCapture::VendorSystemLabel(mode_source);
        const QString mode_label = (vendor && vendor[0]) ? QString::fromUtf8(vendor)
                                                         : QStringLiteral("idle");
        const QString feed = !session_active && !pending_other ? QStringLiteral("idle")
                             : feed_live                       ? QStringLiteral("live")
                             : session_active                  ? QStringLiteral("hold")
                                                               : QStringLiteral("start");
        const QString status = QStringLiteral("SDK :6742 | %1 | %2 | %3 | %4 ok / %5 err")
                                   .arg(feed)
                                   .arg(mode_label)
                                   .arg(game)
                                   .arg(valid)
                                   .arg(err);
        if(status_label_->text() != status)
            status_label_->setText(status);
    }

    const GameLightingBridge::DeviceSample& kb_sample =
        snap.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
    if(ambx_compass_)
    {
        if(ambx_live)
            ambx_compass_->setFromCube(kb_sample);
        else
        {
            GameLightingBridge::DeviceSample empty;
            ambx_compass_->setFromCube(empty);
        }
    }
    if(ambx_cube_grid_)
    {
        if(ambx_live)
            ambx_cube_grid_->setFromSample(kb_sample);
        else
            ambx_cube_grid_->clear();
    }
    if(lightfx_grid_)
    {
        if(lfx_live)
            lightfx_grid_->setFromSample(kb_sample);
        else
            lightfx_grid_->clear();
    }
    /* Live cube: push room when the 9×3 changes; blank room when the cube goes inactive. */
    const bool cube_has_grid =
        cube_live && kb_sample.active && kb_sample.has_grid && kb_sample.grid_rgb.size() >= 27u * 3u;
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
    else if(!last_feed_rgb_.empty())
    {
        last_feed_rgb_.clear();
        emit ParametersChanged();
    }
    if(ambx_live && ambx_status_)
    {
        const ChannelLook look = AnalyzeChannel(kb_sample);
        QString line = kb_sample.active
                           ? QStringLiteral("amBX cube 9×3 %1 → room radar").arg(look.label)
                           : QStringLiteral("amBX cube idle");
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
            line += QStringLiteral(" | fan %.0f%% rumble %.0f%%").arg(fmax * 100.f).arg(rmax * 100.f);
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

    if(lfx_live && lightfx_status_)
    {
        const ChannelLook look = AnalyzeChannel(kb_sample);
        const QString line = kb_sample.active
                                 ? QStringLiteral("LightFX wash %1 → room radar").arg(look.label)
                                 : QStringLiteral("LightFX wash idle");
        if(lightfx_status_->text() != line)
        {
            lightfx_status_->setText(line);
            lightfx_status_->setToolTip(line);
        }
    }

    /* Channel rows only matter on Logitech/Razer pages (map_controls_). */
    if(ambx_live || lfx_live)
        return;

    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        ChannelRow& ch = channel_rows_[i];
        if(!ch.text || !ch.swatch)
            continue;

        const GameLightingFormat::DeviceId id = static_cast<GameLightingFormat::DeviceId>(i);
        const QString name = QString::fromUtf8(GameLightingFormat::DeviceName(id));
        const GameWrapperCapture::DeviceMapping& map = capture_settings_.devices[i];
        const GameLightingBridge::DeviceSample& sample = snap.devices[i];
        ChannelLook look = AnalyzeChannel(sample);

        if(ch.row)
            ch.row->setEnabled(true);
        if(ch.enable)
        {
            QSignalBlocker block(ch.enable);
            ch.enable->setText(sample.active ? name : QStringLiteral("%1 (idle)").arg(name));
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

        const QString line = sample.active
                                 ? QStringLiteral("%1 %2").arg(grid, look.label)
                                 : QStringLiteral("idle");
        if(line != ch.last_line)
        {
            ch.last_line = line;
            ch.text->setText(line);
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

