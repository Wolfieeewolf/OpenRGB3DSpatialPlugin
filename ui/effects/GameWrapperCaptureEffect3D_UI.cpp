// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCaptureEffect3D.h"
#include "GameWrapperLightPicker.h"
#include "GameArtLookup.h"
#include "Game/AmbxHapticsOutput.h"
#include "GameWrapperCaptureEffect3D_UI_Helpers.h"
#include "GameWrapperCaptureWidgets.h"
#include "GameWrapperStatusCard.h"
#include "GameWrapperSessionMonitor.h"
#include "Game/GameLightingFormat.h"
#include "PluginCard.h"
#include "PluginStatusChip.h"
#include "PluginTabBar.h"
#include "PluginTheme.h"
#include "PluginUiUtils.h"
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
#include <algorithm>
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

} // namespace

/** A saved game as shown to the user: "Metro.exe (iCUE)" for "cg:Metro.exe". */
static QString GameLabel(const std::string& key)
{
    const QString exe = GameArtLookup::ExeFromSource(QString::fromStdString(key));
    return QStringLiteral("%1 (%2)").arg(exe.isEmpty() ? QString::fromStdString(key) : exe,
                                        QString::fromUtf8(GameWrapperCapture::VendorSystemLabel(key)));
}

static QVBoxLayout* HostLayout(QWidget* host)
{
    return host ? qobject_cast<QVBoxLayout*>(host->layout()) : nullptr;
}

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
    PluginUiFitStackToPage(live_stack_);
    PluginUiFitStackToPage(lights_stack_);
    PluginUiFitStackToPage(tabs_->findChild<QStackedWidget*>(QStringLiteral("qt_tabwidget_stackedwidget")));
    status_card_ = panel_ui_->statusCard;
    /* Signal quality belongs with what the game is doing: under the Live view. */
    if(status_card_ && panel_ui_->livePageLayout)
    {
        live_stack_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        panel_ui_->livePageLayout->insertWidget(1, status_card_);
        panel_ui_->livePageLayout->addStretch(1);
    }
    PluginTheme::MuteLabel(panel_ui_->liveIdleLabel);

    /* Live: amBX radars, LightFX positions, or the wash + channel cards */
    MountAmbxLane(panel_ui_->ambxLiveHost);
    MountSemanticWashLane(panel_ui_->washLiveHost);
    BuildChannelRows(panel_ui_->channelsHost, panel_ui_->channelsLayout);

    /* Lights: one row per placed light for amBX and LightFX games */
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

    MountSetupTab(panel_ui_->setupHost);
    MountSetupPicker(panel_ui_->lightsPageLayout);
    connect(tabs_, &QTabWidget::currentChanged, this, &GameWrapperCaptureEffect3D::PlaceChannelCards);

    /* Lights (Razer / Logitech / wash games): the per-game channel map */
    GameWrapperCapture::Settings& s = capture_settings_;
    map_ui_ = std::make_unique<Ui::GameWrapperMapControls>();
    PluginCard* profile_card = new PluginCard(panel_ui_->profileHost);
    profile_card->setTitle(QStringLiteral("Game map"));
    profile_card->setSubtitle(QStringLiteral("Which lights each game channel uses; kept for each game"));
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
    QAction* copy_action =
        profile_ctx->addAction(QStringLiteral("Copy map from the picked game"), map_ui_->copyButton, &QPushButton::click);
    connect(profile_ctx, &QMenu::aboutToShow, copy_action,
            [this, copy_action]() { copy_action->setEnabled(map_ui_->copyButton->isEnabled()); });
    profile_ctx->addAction(QStringLiteral("Reset this game's map"), map_ui_->resetButton, &QPushButton::click);
    profile_ctx->addAction(QStringLiteral("Starting points…"), template_btn_, [this]() {
        if(template_btn_ && template_btn_->isVisible() && template_menu_)
            template_btn_->showMenu();
    });
    profile_card->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(profile_card, &QWidget::customContextMenuRequested, profile_card,
                     [profile_card, profile_ctx](const QPoint& p) {
                         profile_ctx->popup(profile_card->mapToGlobal(p));
                     });

    connect(profile_games_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &GameWrapperCaptureEffect3D::RefreshCopyButton);
    RefreshProfileGamesCombo();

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
    ChannelRow& row = channel_rows_[channel];
    if(row.row)
        row.row->setSubtitle(TargetsSummary(capture_settings_.devices[channel]));
}

GameWrapperCapture::LightPick& GameWrapperCaptureEffect3D::PickFor(std::uint8_t channel, int slot)
{
    GameWrapperCapture::DeviceMapping& m = capture_settings_.devices[channel];
    if(slot >= 0 && static_cast<std::size_t>(slot) < GameWrapperCapture::kChromaLinkSlots)
        return m.link_slots[static_cast<std::size_t>(slot)];
    return m;
}

/* Dropdown ids: "c:<controller key>" for a placed light, "t:<n>" for a part of the room. */
static QStringList PickIds(const GameWrapperCapture::LightPick& pick)
{
    QStringList ids;
    for(const std::string& key : pick.controllers)
        ids << QStringLiteral("c:") + QString::fromStdString(key);
    for(GameWrapperCapture::TargetDevice t : pick.ListedSpatialTargets())
        ids << QStringLiteral("t:%1").arg(static_cast<int>(t));
    return ids;
}

void GameWrapperCaptureEffect3D::ConnectPicker(GameWrapperLightPicker* picker, std::uint8_t channel, int slot)
{
    if(!picker)
    {
        return;
    }
    QObject::connect(picker, &GameWrapperLightPicker::SelectionChanged, this, [this, picker, channel, slot]() {
        GameWrapperCapture::DeviceMapping& mapping = capture_settings_.devices[channel];
        const bool was_empty = !mapping.HasAnyDestination();
        GameWrapperCapture::LightPick& pick = PickFor(channel, slot);
        pick.ClearDestinations();
        for(const QString& id : picker->Selection())
        {
            if(id.startsWith(QStringLiteral("c:")))
                pick.SetController(id.mid(2).toStdString(), true);
            else if(id.startsWith(QStringLiteral("t:")))
                pick.SetTarget(static_cast<GameWrapperCapture::TargetDevice>(id.mid(2).toInt()), true);
        }
        pick.targets &= GameWrapperCapture::kSpatialDestinationBits;
        mapping.chosen = true;
        /* The first light picked turns the channel on. */
        if(was_empty && mapping.HasAnyDestination())
        {
            mapping.enabled = true;
            QSignalBlocker block(channel_rows_[channel].enable);
            channel_rows_[channel].enable->setChecked(true);
        }
        if(!capture_settings_.active_game.empty())
        {
            capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
        }
        RefreshDestButtonFor(channel);
        emit ParametersChanged();
    });
}

void GameWrapperCaptureEffect3D::RebuildDestMenu(std::uint8_t channel)
{
    if(channel >= GameLightingFormat::kDeviceCount)
    {
        return;
    }
    ChannelRow& row = channel_rows_[channel];

    QVector<GameWrapperLightOption> lights;
    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    const std::vector<std::unique_ptr<ControllerTransform>>* list =
        provider ? provider->controllers() : nullptr;
    if(list)
    {
        QStringList labels;
        for(std::size_t ti = 0; ti < list->size(); ++ti)
            labels << ControllerDisplay::FormatControllerTransformLabel((*list)[ti].get(), static_cast<int>(ti));
        const QStringList names = GameWrapperCaptureUi::LightNames(labels);
        for(std::size_t ti = 0; ti < list->size(); ++ti)
        {
            const std::string key = GameWrapperCapture::AmbxPinKey((*list)[ti].get());
            if(!key.empty())
                lights.push_back({QStringLiteral("c:") + QString::fromStdString(key), names.value(static_cast<int>(ti))});
        }
    }
    QVector<GameWrapperLightOption> room;
    for(const SpatialDestInfo& d : kSpatialDestinations)
        room.push_back({QStringLiteral("t:%1").arg(static_cast<int>(d.target)), QString::fromUtf8(d.label)});

    const auto fill = [&](GameWrapperLightPicker* picker, int slot) {
        if(!picker)
            return;
        const QStringList ids = PickIds(PickFor(channel, slot));
        /* Saved lights not in the room right now keep a readable name. */
        QVector<GameWrapperLightOption> all = lights;
        for(const QString& id : ids)
        {
            if(!id.startsWith(QStringLiteral("c:")))
                continue;
            const bool known = std::any_of(all.begin(), all.end(), [&](const GameWrapperLightOption& o) { return o.id == id; });
            if(!known)
                all.push_back({id, QStringLiteral("%1 (not in the room)")
                                       .arg(GameWrapperCaptureUi::ControllerShortLabel(id.mid(2).toStdString()))});
        }
        QSignalBlocker block(picker);
        picker->SetOptions(all, room);
        picker->SetSelection(ids);
    };
    fill(row.picker, -1);
    for(std::size_t k = 0; k < row.link_pickers.size(); ++k)
        fill(row.link_pickers[k], static_cast<int>(k));
    RefreshDestButtonFor(channel);
}

void GameWrapperCaptureEffect3D::RefreshProfileGamesCombo()
{
    if(active_game_label_)
    {
        active_game_label_->setText(capture_settings_.active_game.empty()
                                        ? QStringLiteral("No game playing")
                                        : QStringLiteral("Map for %1")
                                              .arg(GameLabel(capture_settings_.active_game)));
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
        profile_games_combo_->addItem(GameLabel(kv.first), QString::fromStdString(kv.first));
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
    RefreshCopyButton();
    RefreshPreferredSystemCombo();
}

/** Copy needs a saved game picked that is not the one playing. */
void GameWrapperCaptureEffect3D::RefreshCopyButton()
{
    if(!map_ui_ || !profile_games_combo_)
        return;
    const QString key = profile_games_combo_->currentData().toString();
    profile_games_combo_->setEnabled(profile_games_combo_->count() > 0);
    map_ui_->copyButton->setEnabled(!key.isEmpty() && key.toStdString() != capture_settings_.active_game);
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
        QStringLiteral("Automatic keeps whichever system the game used first. (Ctrl+Shift+L)"));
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
    const bool cube = GameWrapperCapture::IsCubeMode(mode);
    const bool semantic = GameWrapperCapture::IsSemanticWashMode(mode);

    if(live_stack_)
        live_stack_->setCurrentIndex(hub ? kLiveIdle : cube ? kLiveAmbx : kLiveMap);
    const bool lightfx = mode == GameWrapperCapture::FeedMode::LightFx;
    if(ambx_live_card_)
        ambx_live_card_->setVisible(!lightfx);
    if(lightfx_live_card_)
        lightfx_live_card_->setVisible(lightfx);
    if(panel_ui_ && panel_ui_->washLiveHost)
        panel_ui_->washLiveHost->setVisible(semantic);
    /* A game starting brings Live forward; a game ending leaves the tab alone. */
    if(tabs_ && feed_mode_ready_ && !hub && was_hub)
        tabs_->setCurrentIndex(kTabLive);

    ApplySemanticWashCopy(mode);
    /* A live game sets up its own system; with no game the picker's choice stays. */
    ApplyLightsMode(hub ? lights_mode_ : mode);
}

void GameWrapperCaptureEffect3D::ApplyLightsMode(GameWrapperCapture::FeedMode mode)
{
    if(mode == GameWrapperCapture::FeedMode::Hub || mode == GameWrapperCapture::FeedMode::Msi)
        mode = GameWrapperCapture::FeedMode::Ambx;
    lights_mode_ = mode;

    const bool semantic = GameWrapperCapture::IsSemanticWashMode(mode);
    const bool mapped = !GameWrapperCapture::IsCubeMode(mode);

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
    RebuildAmbxPinRows(); /* amBX and LightFX name their places differently */

    const size_t kb_ch = static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard);
    const GameWrapperCapture::SemanticWashCopy& wash_copy =
        GameWrapperCapture::SemanticWashCopyFor(semantic ? mode : GameWrapperCapture::FeedMode::Msi);
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        ChannelRow& ch = channel_rows_[i];
        if(!ch.row)
            continue;
        /* Only the devices this system's games send their own lighting for. */
        const GameLightingFormat::DeviceId channel = static_cast<GameLightingFormat::DeviceId>(i);
        ch.row->setVisible(GameWrapperCapture::ChannelSentBy(mode, channel));
        if(!semantic && i != kb_ch)
            ch.row->setTitle(QString::fromUtf8(GameWrapperCapture::ChannelTitleFor(mode, channel)));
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
                ch.enable->setAccessibleName(QStringLiteral("Show the game's keyboard channel"));
                ch.enable->setToolTip(QStringLiteral("Show what the game sends on this channel."));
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
    setup_picker_->setToolTip(QStringLiteral("Set up each system's lights before you play. "
                                             "Switches by itself when a game starts."));
    using GameWrapperCapture::FeedMode;
    const std::pair<const char*, FeedMode> systems[] = {
        {"amBX", FeedMode::Ambx},         {"Razer Chroma", FeedMode::Razer},
        {"Logitech", FeedMode::Logitech}, {"Alienware LightFX", FeedMode::LightFx},
        {"Corsair iCUE", FeedMode::Icue},
    };
    for(const std::pair<const char*, FeedMode>& s : systems)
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
        template_menu_->addAction(QStringLiteral("Each device to its matching light"), this, [this, refresh]() {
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
                 : QStringLiteral("Keyboard colours on every light");
    template_menu_->addAction(kb_room, this, [this, refresh]() {
        GameWrapperCapture::ApplyPresetKeyboardWholeRoom(capture_settings_);
        refresh();
    });
    if(!semantic)
    {
        template_menu_->addAction(QStringLiteral("Everything on every light"), this, [this, refresh]() {
            GameWrapperCapture::ApplyPresetAllWholeRoom(capture_settings_);
            refresh();
        });
    }
}
