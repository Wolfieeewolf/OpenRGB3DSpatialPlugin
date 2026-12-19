// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCaptureEffect3D.h"
#include "Game/AmbxHapticsOutput.h"
#include "GameWrapperCaptureEffect3D_UI_Helpers.h"
#include "GameWrapperCaptureWidgets.h"
#include "GameWrapperStatusCard.h"
#include "GameArtLookup.h"
#include "Game/Cs2GsiListener.h"
#include "GameWrapperSessionMonitor.h"
#include "Game/GameLightingBridge.h"
#include "Game/GameLightingFormat.h"
#include "PluginCard.h"
#include "PluginCardSection.h"
#include "PluginTheme.h"
#include "ControllerDisplayUtils.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"
#include "ui_GameWrapperAmbxBridgeCard.h"
#include "ui_GameWrapperCapturePanel.h"
#include "ui_GameWrapperMapControls.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QTimer>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <map>
#include <memory>
#include <string>
#include <vector>

using GameWrapperCaptureUi::TargetsSummary;
using GameWrapperCaptureUi::kSpatialDestinations;
using GameWrapperCaptureUi::SpatialDestInfo;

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
        QVBoxLayout* bl2 = new QVBoxLayout(panel_ui_->bannerHost);
        bl2->setContentsMargins(0, 0, 0, 0);
        bl2->addWidget(banner_);
    }

    status_card_ = panel_ui_->statusCard;
    mode_stack_ = panel_ui_->modeStack;
    logitech_page_ = panel_ui_->logitechPage;
    razer_page_ = panel_ui_->razerPage;
    wash_page_ = panel_ui_->washPage;
    MountPreferredSystemRow(root);

    {
        PluginCard* hub_card = new PluginCard(panel_ui_->hubCardHost);
        hub_card->setTitle(QStringLiteral("Idle"));
        hub_card->setSubtitle(QStringLiteral("Waiting for a wrapped game"));
        hub_card->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);
        if(panel_ui_->hubPageLayout)
            panel_ui_->hubPageLayout->removeWidget(panel_ui_->hubBodyLabel);
        panel_ui_->hubBodyLabel->setParent(hub_card);
        hub_card->body()->addWidget(panel_ui_->hubBodyLabel);
        QVBoxLayout* host_l = new QVBoxLayout(panel_ui_->hubCardHost);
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
        QVBoxLayout* lights_l = new QVBoxLayout(panel_ui_->ambxLightsHost);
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

void GameWrapperCaptureEffect3D::MountPreferredSystemRow(QWidget* root)
{
    if(!root || preferred_system_row_)
        return;
    QVBoxLayout* root_l = qobject_cast<QVBoxLayout*>(root->layout());
    if(!root_l)
        return;

    preferred_system_row_ = new QWidget(root);
    preferred_system_row_->setObjectName(QStringLiteral("preferredSystemRow"));
    QHBoxLayout* row = new QHBoxLayout(preferred_system_row_);
    row->setContentsMargins(0, 0, 0, 4);
    row->setSpacing(8);

    preferred_system_label_ = new QLabel(QStringLiteral("Lighting system"), preferred_system_row_);
    preferred_system_label_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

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

    QShortcut* sc = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+L")), preferred_system_row_);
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
        RefreshAmbxSetupStatus(true);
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


