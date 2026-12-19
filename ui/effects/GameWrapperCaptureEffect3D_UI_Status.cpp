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

#include <QCheckBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using GameWrapperCaptureUi::AnalyzeChannel;
using GameWrapperCaptureUi::ChannelLook;
using GameWrapperCaptureUi::DescribeHue;
using GameWrapperCaptureUi::TargetsSummary;

namespace {

/** Compass cell index 0..8 → NW..SE (row-major, N = front wall). */
const char* AmbxCellDir(int cell)
{
    static const char* kDir[9] = {"NW", "N", "NE", "W", "C", "E", "SW", "S", "SE"};
    return (cell >= 0 && cell < 9) ? kDir[cell] : "?";
}

QString AmbxBuildLiveConsole(const GameLightingBridge::DeviceSample& kb,
                             const GameLightingBridge::LightingSnapshot& snap,
                             QString* out_sig)
{
    static const char* kBands[3] = {"Top", "Mid", "Bot"};
    QString text;
    QString sig;

    if(!kb.active || !GameWrapperCapture::IsAmbxCubeGrid(kb))
    {
        text = QStringLiteral("cube idle — no 9\u00d73 grid yet");
        if(out_sig)
            *out_sig = text;
        return text;
    }

    for(int band = 0; band < 3; ++band)
    {
        QStringList lit;
        for(int cell = 0; cell < 9; ++cell)
        {
            const int crow = cell / 3;
            const int ccol = cell % 3;
            const int row = band * 3 + crow;
            const std::size_t off = ((std::size_t)row * 3u + (std::size_t)ccol) * 3u;
            const float r = kb.grid_rgb[off + 0] / 255.f;
            const float g = kb.grid_rgb[off + 1] / 255.f;
            const float b = kb.grid_rgb[off + 2] / 255.f;
            if(std::max({r, g, b}) < 0.04f)
                continue;
            const QString hue = DescribeHue(r, g, b);
            lit << QStringLiteral("%1:%2").arg(QLatin1String(AmbxCellDir(cell)), hue);
            sig += QString::number(kb.grid_rgb[off + 0]) + QChar(',')
                   + QString::number(kb.grid_rgb[off + 1]) + QChar(',')
                   + QString::number(kb.grid_rgb[off + 2]) + QChar(';');
        }
        text += QString::fromLatin1(kBands[band]);
        text += lit.isEmpty() ? QStringLiteral("  —")
                              : QStringLiteral("  ") + lit.join(QStringLiteral("  "));
        text += QChar('\n');
    }

    if(snap.has_ambx_aux)
    {
        float fmax = 0.f, rmax = 0.f;
        int fcell = -1, rcell = -1;
        std::uint8_t wave = 0;
        QStringList fans;
        QStringList rumbles;
        for(int i = 0; i < 9; ++i)
        {
            const float f = snap.ambx_fan[(size_t)i];
            const float r = snap.ambx_rumble[(size_t)i];
            if(f > 0.02f)
                fans << QStringLiteral("%1 %2%").arg(QLatin1String(AmbxCellDir(i))).arg(qRound(f * 100.f));
            if(r > 0.02f)
                rumbles << QStringLiteral("%1 %2%").arg(QLatin1String(AmbxCellDir(i))).arg(qRound(r * 100.f));
            if(f >= fmax)
            {
                fmax = f;
                fcell = i;
            }
            if(r >= rmax)
            {
                rmax = r;
                rcell = i;
                if(snap.has_ambx_waveforms)
                    wave = snap.ambx_rumble_wave[(size_t)i];
            }
        }
        if(fmax > 0.02f)
        {
            text += QStringLiteral("Fan   max %1% @ %2")
                        .arg(qRound(fmax * 100.f))
                        .arg(QLatin1String(AmbxCellDir(fcell)));
            if(fans.size() > 1)
                text += QStringLiteral("  (") + fans.join(QStringLiteral(", ")) + QChar(')');
            text += QChar('\n');
        }
        else
        {
            text += QStringLiteral("Fan   off\n");
        }
        if(rmax > 0.02f)
        {
            text += QStringLiteral("Rumble max %1% @ %2")
                        .arg(qRound(rmax * 100.f))
                        .arg(QLatin1String(AmbxCellDir(rcell)));
            if(snap.has_ambx_waveforms && wave != 0)
                text += QStringLiteral("  %1").arg(QLatin1String(AmbxWaveformLabel(wave)));
            if(rumbles.size() > 1)
                text += QStringLiteral("  (") + rumbles.join(QStringLiteral(", ")) + QChar(')');
            text += QChar('\n');
        }
        else
        {
            text += QStringLiteral("Rumble off\n");
        }
        sig += QStringLiteral("f%1r%2w%3")
                   .arg(qRound(fmax * 100.f))
                   .arg(qRound(rmax * 100.f))
                   .arg((int)wave);
    }
    else
    {
        text += QStringLiteral("Fan/Rumble  — no AmbxAux\n");
        sig += QStringLiteral("noaux");
    }

    if(out_sig)
        *out_sig = sig;
    return text.trimmed();
}

} // namespace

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

    const bool session_active =
        !snap.source.empty()
        && (snap.has_devices || snap.has_ambx_aux || snap.semantic_cue.present);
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
                             ? QStringLiteral("\u2014")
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
            if(ambx_fan_meter_)
                ambx_fan_meter_->clear();
            if(ambx_rumble_meter_)
                ambx_rumble_meter_->clear();
            if(ambx_console_)
            {
                ambx_console_->setPlainText(QStringLiteral("— waiting for amBX feed —"));
                ambx_console_sig_.clear();
            }
            emit ParametersChanged();
        }
    }

    const bool ambx_live = feed_mode == GameWrapperCapture::FeedMode::Ambx;
    const bool semantic_live = GameWrapperCapture::IsSemanticWashMode(feed_mode);
    const bool cube_live = ambx_live;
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
        else if(game != QLatin1String("\u2014"))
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
                               ? QStringLiteral("Top/Mid/Bottom %1 \u2192 room").arg(look.label)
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
                if(ambx_fan_meter_)
                    ambx_fan_meter_->setLevel(fmax);
                if(ambx_rumble_meter_)
                    ambx_rumble_meter_->setLevel(rmax, snap.has_ambx_waveforms ? wave : 0);
            }
            else
            {
                if(ambx_fan_meter_)
                    ambx_fan_meter_->clear();
                if(ambx_rumble_meter_)
                    ambx_rumble_meter_->clear();
            }
            if(ambx_status_->text() != line)
            {
                ambx_status_->setText(line);
                ambx_status_->setToolTip(line);
            }
            if(ambx_console_)
            {
                QString sig;
                const QString dump = AmbxBuildLiveConsole(kb_sample, snap, &sig);
                if(sig != ambx_console_sig_)
                {
                    ambx_console_sig_ = sig;
                    ambx_console_->setPlainText(dump);
                }
            }
        }
        else
        {
            if(ambx_fan_meter_)
                ambx_fan_meter_->clear();
            if(ambx_rumble_meter_)
                ambx_rumble_meter_->clear();
            if(ambx_status_->text() != QStringLiteral("Waiting for an amBX game"))
            {
                ambx_status_->setText(QStringLiteral("Waiting for an amBX game"));
                ambx_status_->setToolTip(QStringLiteral("Live amBX cube \u2192 room radar from your seat."));
            }
            if(ambx_console_ && !ambx_console_sig_.isEmpty())
            {
                ambx_console_->setPlainText(QStringLiteral("— waiting for amBX feed —"));
                ambx_console_sig_.clear();
            }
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
                const GameLightingBridge::SemanticCueSample& cue = snap.semantic_cue;
                const QString winner = cue.winner.empty()
                                           ? QStringLiteral("(none)")
                                           : QString::fromUtf8(cue.winner.c_str(), (int)cue.winner.size());
                const char* kind_s = "none";
                if(cue.winner_kind == static_cast<std::uint8_t>(GameLightingFormat::SemanticCueKind::State))
                    kind_s = "state";
                else if(cue.winner_kind == static_cast<std::uint8_t>(GameLightingFormat::SemanticCueKind::Event))
                    kind_s = "event";
                line = QStringLiteral("%1 %2 \u00b7 %3 p%4 \u00b7 %5 \u00b7 %6")
                           .arg(kind, winner, QLatin1String(kind_s))
                           .arg(cue.winner_priority)
                           .arg(look.label, dest);
                if(!cue.game.empty())
                    tip = QStringLiteral(
                             "CgSDK game=%1 \u00b7 %2 active \u00b7 CgCueMap look (or wash fallback) \u2192 Cue destinations.")
                              .arg(QString::fromUtf8(cue.game.c_str(), (int)cue.game.size()))
                              .arg(cue.actives.size());
                else
                    tip = QStringLiteral("%1 active cues \u00b7 CgCueMap / wash \u2192 Cue destinations.")
                              .arg(cue.actives.size());
            }
            else
            {
                line = kb_sample.active ? QStringLiteral("%1 %2 \u00b7 %3").arg(kind, look.label, dest)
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
            grid = QStringLiteral("%1\u00d7%2").arg(sample.grid_rows).arg(sample.grid_cols);
        else if(sample.active)
            grid = QStringLiteral("1\u00d71");
        else
            grid = QStringLiteral("\u2014");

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
                QStringLiteral("%1 %2 \u2192 %3\nlit %4  var %5")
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

