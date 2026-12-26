// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCaptureEffect3D.h"
#include "GameWrapperCaptureEffect3D_UI_Helpers.h"
#include "GameWrapperCaptureWidgets.h"
#include "GameWrapperStatusCard.h"
#include "GameArtLookup.h"
#include "Game/GameLightingBridge.h"
#include "Game/GameLightingFormat.h"
#include "PluginCard.h"
#include "PluginTheme.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

using GameWrapperCaptureUi::AnalyzeChannel;
using GameWrapperCaptureUi::ChannelLook;
using GameWrapperCaptureUi::TargetsSummary;

void GameWrapperCaptureEffect3D::RefreshStatusLabel()
{
    const GameLightingBridge::Stats stats = GameLightingBridge::GetStats();
    const bool connected = GameLightingBridge::IsConnected();
    const GameLightingBridge::LightingSnapshot snap = GameLightingBridge::GetSnapshot();
    const std::string prev_game = capture_settings_.active_game;

    const bool session_active =
        !snap.source.empty() && snap.HasContent();
    const bool feed_live = connected && session_active;

    const GameWrapperCapture::FeedMode snap_mode =
        GameWrapperCapture::DetectFeedMode(session_active ? snap.source : std::string{});
    const GameWrapperCapture::FeedMode pending_mode =
        GameWrapperCapture::DetectFeedMode(stats.last_source);
    const bool pending_other =
        pending_mode != GameWrapperCapture::FeedMode::Hub && pending_mode != snap_mode;

    std::string mode_source;
    if(session_active)
    {
        banner_last_source_ = snap.source;
        mode_source = pending_other ? stats.last_source : snap.source;
    }
    else if(pending_other)
    {
        banner_last_source_ = stats.last_source;
        mode_source = stats.last_source;
    }
    else
    {
        banner_last_source_.clear();
    }

    if(!mode_source.empty())
    {
        GameWrapperCapture::SyncActiveGameProfile(capture_settings_, mode_source);
        if(capture_settings_.active_game != prev_game)
        {
            RefreshProfileGamesCombo();
        }
    }
    else
    {
        GameWrapperCapture::FillDefaultLights(capture_settings_);
    }
    if(map_changes_shown_ != capture_settings_.map_changes)
    {
        map_changes_shown_ = capture_settings_.map_changes;
        RefreshMapRowWidgets();
    }

    /* Remember which systems this game has spoken, for the "Game with two systems" tile. */
    if(session_active && !capture_settings_.active_game.empty())
    {
        std::set<int>& seen = systems_seen_[GameWrapperCapture::PreferredGameKey(capture_settings_.active_game)];
        const std::size_t before = seen.size();
        seen.insert((int)snap_mode);
        if(pending_other)
            seen.insert((int)pending_mode);
        if(seen.size() != before)
            RefreshPreferredSystemCombo();
    }

    const QString src = QString::fromStdString(banner_last_source_);
    const QString system = src.isEmpty()
                               ? QString()
                               : QString::fromUtf8(GameWrapperCapture::VendorSystemLabel(banner_last_source_));
    banner_->setGame(system, GameArtLookup::ExeFromSource(src), feed_live);
    banner_->setWarning(status_card_->probeSdkServer()
                            ? QString()
                            : QStringLiteral("The SDK server is off, so games can't reach your lights. "
                                             "Turn it on in OpenRGB's SDK Server tab."));

    const GameWrapperCapture::FeedMode feed_mode = GameWrapperCapture::DetectFeedMode(mode_source);
    if(feed_mode_ready_ && feed_mode != last_feed_mode_)
    {
        const bool leaving_game = last_feed_mode_ != GameWrapperCapture::FeedMode::Hub;
        ApplyFeedMode(feed_mode);
        if(feed_mode == GameWrapperCapture::FeedMode::Hub && leaving_game)
        {
            last_feed_rgb_.clear();
            wash_swatch_->clear();
            wash_live_card_->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);
            ApplySemanticWashCopy(GameWrapperCapture::FeedMode::Hub);
            emit ParametersChanged();
        }
    }

    const bool ambx_live = feed_mode == GameWrapperCapture::FeedMode::Ambx;
    const bool semantic_live = GameWrapperCapture::IsSemanticWashMode(feed_mode);
    const bool cube_live = GameWrapperCapture::IsCubeMode(feed_mode);
    RebuildAmbxPinRows();

    {
        const QString feed = !session_active && !pending_other ? QStringLiteral("idle")
                             : feed_live                       ? QStringLiteral("live")
                             : session_active                  ? QStringLiteral("hold")
                                                               : QStringLiteral("start");
        status_card_->setState(feed, stats.packets_valid, stats.packets_error);

        /* Layer card chip */
        const QString vendor = QString::fromUtf8(GameWrapperCapture::VendorSystemLabel(mode_source));
        if(!status_card_->probeSdkServer())
        {
            card_text_ = QStringLiteral("SDK server off");
            card_level_ = 2;
        }
        else if(feed_live)
        {
            card_text_ = vendor.isEmpty() ? QStringLiteral("Live") : QStringLiteral("Live \u00b7 %1").arg(vendor);
            card_level_ = 1;
        }
        else if(session_active || pending_other)
        {
            card_text_ = QStringLiteral("Game quiet");
            card_level_ = 0;
        }
        else
        {
            card_text_ = QStringLiteral("Waiting for a game");
            card_level_ = 0;
        }
    }

    const GameLightingBridge::DeviceSample& kb_sample =
        snap.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
    {
        GameLightingBridge::DeviceSample empty;
        for(int band = 0; band < 3; ++band)
        {
            if(ambx_live)
                ambx_compass_[band]->setFromCube(kb_sample, band);
            else
                ambx_compass_[band]->setFromCube(empty, band);
        }
        for(int depth = 0; depth < 3; ++depth)
        {
            if(feed_mode == GameWrapperCapture::FeedMode::LightFx)
                lightfx_view_[depth]->setFromSample(GameWrapperCaptureUi::LightFxFace(kb_sample, depth));
            else
                lightfx_view_[depth]->clear();
        }
    }
    if(semantic_live)
        wash_swatch_->setFromSample(kb_sample);
    else
        wash_swatch_->clear();

    /* The room grid follows the game's picture. */
    std::vector<std::uint8_t> feed_rgb;
    if((semantic_live || cube_live) && kb_sample.active)
    {
        if(kb_sample.has_grid)
        {
            feed_rgb.assign(kb_sample.grid_rgb.begin(), kb_sample.grid_rgb.end());
        }
        else
        {
            for(float channel : {kb_sample.r, kb_sample.g, kb_sample.b})
                feed_rgb.push_back((std::uint8_t)std::lround(std::clamp(channel, 0.f, 1.f) * 255.f));
        }
    }
    if(feed_rgb != last_feed_rgb_)
    {
        last_feed_rgb_ = std::move(feed_rgb);
        emit ParametersChanged();
    }
    /* Room fan / rumble meters (strongest anywhere) and the Feel tab (left / right) */
    if(ambx_live && snap.has_ambx_aux)
    {
        float fmax = 0.f, rmax = 0.f;
        std::uint8_t wave = 0;
        for(int i = 0; i < 9; ++i)
        {
            fmax = std::max(fmax, snap.ambx_fan[(size_t)i]);
            if(snap.ambx_rumble[(size_t)i] > rmax)
            {
                rmax = snap.ambx_rumble[(size_t)i];
                wave = snap.has_ambx_waveforms ? snap.ambx_rumble_wave[(size_t)i] : 0;
            }
        }
        ambx_fan_meter_->setLevel(fmax);
        ambx_rumble_meter_->setLevel(rmax, wave);
    }
    else
    {
        ambx_fan_meter_->clear();
        ambx_rumble_meter_->clear();
    }
    RefreshFeelTab(snap, ambx_live);

    const GameWrapperCapture::SemanticWashCopy& wash_copy =
        GameWrapperCapture::SemanticWashCopyFor(
            semantic_live ? feed_mode : GameWrapperCapture::FeedMode::Msi);
    wash_live_card_->setStatus(semantic_live ? QStringLiteral("Live") : QStringLiteral("Idle"),
                               semantic_live ? PluginTheme::Status::Active
                                             : PluginTheme::Status::Off);
    if(semantic_live)
    {
        const ChannelLook look = AnalyzeChannel(kb_sample);
        const GameWrapperCapture::DeviceMapping& cue_map =
            capture_settings_.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
        const QString no_lights = cue_map.HasAnyDestination() ? QString()
                                                              : QStringLiteral(" \u00b7 no lights chosen yet");
        QString line;
        QString tip = QStringLiteral("Choose which lights show it on the card below.");
        if(feed_mode == GameWrapperCapture::FeedMode::Icue && snap.semantic_cue.present)
        {
            /* iCUE games name what is happening ("low health"); show that name. */
            const GameLightingBridge::SemanticCueSample& cue = snap.semantic_cue;
            QString what = QString::fromUtf8(cue.winner.c_str(), (int)cue.winner.size());
            what.replace(QLatin1Char('_'), QLatin1Char(' '));
            line = what.isEmpty() ? QStringLiteral("%1%2").arg(look.label, no_lights)
                                  : QStringLiteral("%1 \u00b7 %2%3").arg(what, look.label, no_lights);
            if(cue.actives.size() > 1)
                tip = QStringLiteral("%1 things happening at once; the most important one shows. %2")
                          .arg(cue.actives.size())
                          .arg(tip);
        }
        else
        {
            line = kb_sample.active ? QStringLiteral("%1%2").arg(look.label, no_lights)
                                    : QStringLiteral("Nothing yet");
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

    if(cube_live)
        return;

    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        ChannelRow& ch = channel_rows_[i];
        if(semantic_live && i != static_cast<std::uint8_t>(GameLightingFormat::DeviceId::Keyboard))
            continue;

        const GameLightingFormat::DeviceId id = static_cast<GameLightingFormat::DeviceId>(i);
        const GameWrapperCapture::DeviceMapping& map = capture_settings_.devices[i];
        const GameLightingBridge::DeviceSample& sample =
            semantic_live ? kb_sample : snap.devices[i];
        const ChannelLook look = AnalyzeChannel(sample);

        if(semantic_live && id == GameLightingFormat::DeviceId::Keyboard)
            ch.row->setTitle(QString::fromUtf8(wash_copy.channel_title));
        ch.row->setStatus(sample.active ? QStringLiteral("Live") : QStringLiteral("Idle"),
                         sample.active ? PluginTheme::Status::Active : PluginTheme::Status::Off);
        const QString name =
            (semantic_live && id == GameLightingFormat::DeviceId::Keyboard)
                ? QString::fromUtf8(wash_copy.channel_title)
                : QString::fromUtf8(GameLightingFormat::DeviceName(id));
        const QString shown = QStringLiteral("%1: %2\nShows on: %3").arg(name, look.label, TargetsSummary(map));
        if(shown != ch.last_shown)
        {
            ch.last_shown = shown;
            ch.text->setText(look.label);
            ch.text->setToolTip(shown);
            ch.row->setSubtitle(TargetsSummary(map));
        }

        ch.swatch->setColor(look.swatch);
        ch.matrix->setFromSample(sample);
    }
}
