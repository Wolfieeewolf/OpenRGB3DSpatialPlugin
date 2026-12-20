// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCaptureEffect3D.h"
#include "Game/AmbxHapticsOutput.h"
#include "GameWrapperCaptureEffect3D_UI_Helpers.h"
#include "GameWrapperCaptureWidgets.h"
#include "GameWrapperStatusCard.h"
#include "Game/Cs2GsiListener.h"
#include "GameWrapperSessionMonitor.h"
#include "Game/GameLightingFormat.h"
#include "PluginCard.h"
#include "PluginStatusChip.h"
#include "PluginTabBar.h"
#include "PluginTheme.h"
#include "ControllerDisplayUtils.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"
#include "ui_GameWrapperCapturePanel.h"
#include "ui_GameWrapperMapControls.h"

#include <QAction>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QComboBox>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <map>
#include <memory>
#include <string>
#include <vector>

using GameWrapperCaptureUi::TargetsSummary;
using GameWrapperCaptureUi::kSpatialDestinations;
using GameWrapperCaptureUi::SpatialDestInfo;

namespace
{
/* Tab and page order in ui/forms/GameWrapperCapturePanel.ui */
enum Tab { kTabLive = 0, kTabLights = 1, kTabFeel = 2, kTabSetup = 3 };
enum LivePage { kLiveIdle = 0, kLiveAmbx = 1, kLiveMap = 2 };
enum LightsPage { kLightsAmbx = 0, kLightsMap = 1 };

QVBoxLayout* HostLayout(QWidget* host)
{
    return host ? qobject_cast<QVBoxLayout*>(host->layout()) : nullptr;
}
} // namespace

GameWrapperCaptureEffect3D::GameWrapperCaptureEffect3D(QWidget* parent)
    : SpatialEffect3D(parent)
{
    effect_intensity = 100;
    effect_sharpness = 100;
    session_monitor_ = new GameWrapperSessionMonitor(this);
    session_monitor_->start(500);
    AmbxHapticsOutput::AddUser(); /* amBX fans / rumble follow the game while this effect exists */
}

GameWrapperCaptureEffect3D::~GameWrapperCaptureEffect3D()
{
    if(session_monitor_)
        session_monitor_->stop();
    if(cs2_gsi_)
        cs2_gsi_->Stop();
    AmbxHapticsOutput::RemoveUser();
}


QString GameWrapperCaptureEffect3D::CardStatusText(int& level) const
{
    level = card_level_;
    return card_text_;
}


void GameWrapperCaptureEffect3D::SetupCustomUI(QWidget* parent)
{
    QWidget* root = new QWidget(parent);
    panel_ui_ = std::make_unique<Ui::GameWrapperCapturePanel>();
    panel_ui_->setupUi(root);

    banner_ = new GameWrapperBanner(panel_ui_->bannerHost);
    panel_ui_->bannerHostLayout->addWidget(banner_);

    tabs_ = panel_ui_->tabs;
    PluginTabWidgetAccess::Adopt(tabs_);
    live_stack_ = panel_ui_->liveStack;
    lights_stack_ = panel_ui_->lightsStack;
    status_card_ = panel_ui_->statusCard;
    if(QLabel* idle = panel_ui_->liveIdleLabel)
    {
        QPalette pal = idle->palette();
        pal.setColor(QPalette::WindowText, PluginTheme::MutedText(pal));
        idle->setPalette(pal);
    }

    /* Live: amBX radars, or the wash + channel cards */
    MountAmbxLane(panel_ui_->ambxLiveHost);
    MountSemanticWashLane(panel_ui_->washLiveHost);
    BuildChannelRows(panel_ui_->channelsHost, panel_ui_->channelsLayout);

    /* Lights: one row per placed light for amBX games */
    ambx_lights_card_ = new PluginCard(panel_ui_->ambxLightsHost);
    ambx_lights_card_->setTitle(QStringLiteral("Lights"));
    ambx_lights_card_->setSubtitle(QStringLiteral("Auto follows each light's place in the room"));
    ambx_lights_card_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    ambx_pins_host_ = new QWidget(ambx_lights_card_);
    ambx_pins_layout_ = new QVBoxLayout(ambx_pins_host_);
    ambx_pins_layout_->setContentsMargins(0, 0, 0, 0);
    ambx_pins_layout_->setSpacing(2);
    ambx_lights_card_->body()->addWidget(ambx_pins_host_);
    panel_ui_->ambxLightsHostLayout->addWidget(ambx_lights_card_);
    RebuildAmbxPinRows();

    MountFeelTab(panel_ui_->feelHost);

    cs2_gsi_ = new Cs2GsiListener(this);
    MountSetupTab(panel_ui_->setupHost);
    MountSetupPicker(panel_ui_->lightsPageLayout);
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int index) {
        PlaceChannelCards(index);
        if(index == kTabSetup)
            RefreshSetupStatus(true);
    });
    {
        QString err;
        if(!cs2_gsi_->Start(Cs2GsiListener::kDefaultPort, &err) && setup_cs2_chip_)
            setup_cs2_chip_->setToolTip(QStringLiteral("CS2 listener could not start: %1").arg(err));
        connect(cs2_gsi_, &Cs2GsiListener::statusChanged, this,
                &GameWrapperCaptureEffect3D::RefreshCs2GsiStatus);
    }

    /* Lights (Razer / Logitech / wash games): the per-game channel map */
    GameWrapperCapture::Settings& s = capture_settings_;
    map_ui_ = std::make_unique<Ui::GameWrapperMapControls>();
    PluginCard* profile_card = new PluginCard(panel_ui_->profileHost);
    profile_card->setTitle(QStringLiteral("Game profile"));
    profile_card->setSubtitle(QStringLiteral("Which lights each game channel drives, saved per game"));
    profile_card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    QWidget* map_body = new QWidget(profile_card);
    map_ui_->setupUi(map_body);
    profile_card->body()->addWidget(map_body);
    panel_ui_->profileHostLayout->addWidget(profile_card);

    max_blend_check_ = map_ui_->maxBlendCheck;
    max_blend_check_->setChecked(s.max_blend);
    QObject::connect(max_blend_check_, &QCheckBox::toggled, this, [this, &s](bool on) {
        s.max_blend = on;
        if(!s.active_game.empty())
            s.game_profiles[s.active_game] = s.devices;
        emit ParametersChanged();
    });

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

void GameWrapperCaptureEffect3D::MountPreferredSystemTile(QWidget* host)
{
    QVBoxLayout* host_l = HostLayout(host);
    if(!host_l || preferred_system_tile_)
        return;

    preferred_system_tile_ = new PluginCard(host);
    preferred_system_tile_->setTitle(QStringLiteral("Game with two systems"));
    preferred_system_tile_->setSubtitle(QStringLiteral("This game can light the room two ways; pick one"));
    preferred_system_tile_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    preferred_system_combo_ = new QComboBox(preferred_system_tile_);
    preferred_system_combo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    preferred_system_combo_->setAccessibleName(QStringLiteral("Lighting system for this game"));
    preferred_system_combo_->setToolTip(
        QStringLiteral("Automatic keeps whichever system the game started with. (Ctrl+Shift+L)"));
    struct Opt
    {
        const char* id;
        const char* label;
    };
    static const Opt kOpts[] = {
        {"auto", "Automatic"},
        {"chroma", "Razer Chroma"},
        {"ambx", "amBX"},
        {"logitech", "Logitech Lightsync"},
        {"lightfx", "LightFX"},
        {"icue", "Corsair iCUE"},
        {"gamesense", "SteelSeries GameSense"},
        {"msi", "MSI Ambient Link"},
    };
    for(const Opt& o : kOpts)
        preferred_system_combo_->addItem(QString::fromUtf8(o.label), QString::fromUtf8(o.id));
    preferred_system_tile_->body()->addWidget(preferred_system_combo_);
    host_l->addWidget(preferred_system_tile_);

    connect(preferred_system_combo_, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        if(preferred_system_combo_)
            ApplyPreferredSystemId(preferred_system_combo_->currentData().toString());
    });

    QShortcut* sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+L")), host);
    sc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(sc, &QShortcut::activated, this, [this]() {
        if(preferred_system_combo_ && preferred_system_combo_->isVisible())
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
    /* Only shown for a game that has spoken more than one system, or already has a choice saved. */
    const std::map<std::string, std::set<int>>::const_iterator seen = systems_seen_.find(key);
    const bool show = !key.empty() && ((seen != systems_seen_.end() && seen->second.size() > 1) ||
                                       capture_settings_.preferred_system.count(key) > 0);
    if(preferred_system_tile_)
    {
        preferred_system_tile_->setVisible(show);
        preferred_system_tile_->setSubtitle(
            show ? QStringLiteral("%1 can light the room two ways; pick one").arg(QString::fromStdString(key))
                 : QString());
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

void GameWrapperCaptureEffect3D::ApplyFeedMode(GameWrapperCapture::FeedMode mode)
{
    const bool was_hub = last_feed_mode_ == GameWrapperCapture::FeedMode::Hub;
    last_feed_mode_ = mode;

    const bool hub = mode == GameWrapperCapture::FeedMode::Hub;
    const bool ambx = mode == GameWrapperCapture::FeedMode::Ambx;
    const bool semantic = GameWrapperCapture::IsSemanticWashMode(mode);

    if(live_stack_)
        live_stack_->setCurrentIndex(hub ? kLiveIdle : ambx ? kLiveAmbx : kLiveMap);
    if(panel_ui_ && panel_ui_->washLiveHost)
        panel_ui_->washLiveHost->setVisible(semantic);
    if(tabs_ && feed_mode_ready_)
    {
        if(hub)
            tabs_->setCurrentIndex(kTabSetup);
        else if(was_hub)
            tabs_->setCurrentIndex(kTabLive);
    }

    ApplySemanticWashCopy(mode);
    /* A live game sets up its own system; with no game the picker's choice stays. */
    ApplyLightsMode(hub ? lights_mode_ : mode);
    RefreshSetupStatus(true);
}

void GameWrapperCaptureEffect3D::ApplyLightsMode(GameWrapperCapture::FeedMode mode)
{
    if(mode == GameWrapperCapture::FeedMode::Hub || mode == GameWrapperCapture::FeedMode::Msi)
        mode = GameWrapperCapture::FeedMode::Ambx;
    lights_mode_ = mode;

    const bool semantic = GameWrapperCapture::IsSemanticWashMode(mode);
    const bool mapped = mode != GameWrapperCapture::FeedMode::Ambx;

    if(setup_picker_)
    {
        QSignalBlocker block(setup_picker_);
        const int idx = setup_picker_->findData((int)mode);
        if(idx >= 0)
            setup_picker_->setCurrentIndex(idx);
    }
    if(lights_stack_)
        lights_stack_->setCurrentIndex(mapped ? kLightsMap : kLightsAmbx);
    if(template_btn_)
        template_btn_->setVisible(mapped);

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

    RebuildTemplateMenu();
    if(tabs_)
        PlaceChannelCards(tabs_->currentIndex());
}

void GameWrapperCaptureEffect3D::MountSetupPicker(QVBoxLayout* lights_layout)
{
    if(!lights_layout || setup_picker_)
        return;
    QWidget* row = new QWidget(lights_layout->parentWidget());
    QHBoxLayout* l = new QHBoxLayout(row);
    l->setContentsMargins(0, 0, 0, 4);
    l->setSpacing(8);
    l->addWidget(new QLabel(QStringLiteral("Set up lights for"), row));
    setup_picker_ = new QComboBox(row);
    setup_picker_->setToolTip(QStringLiteral("Place each system's lights before you start a game. "
                                             "Switches by itself when a game starts."));
    using GameWrapperCapture::FeedMode;
    const std::pair<const char*, FeedMode> systems[] = {
        {"amBX", FeedMode::Ambx},         {"Razer Chroma", FeedMode::Razer},
        {"Logitech", FeedMode::Logitech}, {"Alienware LightFX", FeedMode::LightFx},
        {"Corsair iCUE", FeedMode::Icue}, {"Counter-Strike 2", FeedMode::GameSense},
    };
    for(const auto& s : systems)
        setup_picker_->addItem(QString::fromUtf8(s.first), (int)s.second);
    l->addWidget(setup_picker_, 1);
    lights_layout->insertWidget(0, row);
    connect(setup_picker_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if(idx >= 0)
            ApplyLightsMode((GameWrapperCapture::FeedMode)setup_picker_->itemData(idx).toInt());
    });
}

void GameWrapperCaptureEffect3D::PlaceChannelCards(int tab_index)
{
    if(!panel_ui_ || !panel_ui_->channelsHost)
        return;
    QWidget* cards = panel_ui_->channelsHost;
    QVBoxLayout* want = tab_index == kTabLights ? panel_ui_->lightsMapLayout : panel_ui_->liveMapLayout;
    if(cards->parentWidget() == want->parentWidget())
        return;
    /* Live: under the wash card. Lights: above the profile card. */
    want->insertWidget(tab_index == kTabLights ? 0 : 1, cards);
}


void GameWrapperCaptureEffect3D::RebuildTemplateMenu()
{
    if(!template_menu_)
    {
        return;
    }
    template_menu_->clear();
    const bool logi = lights_mode_ == GameWrapperCapture::FeedMode::Logitech;
    const bool razer = lights_mode_ == GameWrapperCapture::FeedMode::Razer;
    const bool semantic = GameWrapperCapture::IsSemanticWashMode(lights_mode_);
    const bool hub = lights_mode_ == GameWrapperCapture::FeedMode::Hub;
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
                       GameWrapperCapture::SemanticWashCopyFor(lights_mode_).template_whole_room)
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
