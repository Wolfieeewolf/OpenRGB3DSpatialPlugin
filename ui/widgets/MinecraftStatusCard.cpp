// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftStatusCard.h"
#include "Game/GameTelemetryBridge.h"
#include "Game/RoomSampleConfigPublisher.h"
#include "Game/RoomSampleFrameProtocol.h"
#include "PluginUiUtils.h"

#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QListWidget>
#include <QProgressBar>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

static unsigned long long SteadyMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

/** Label + thin coloured bar + value, on one line. */
static QWidget* StatRow(QWidget* parent, const QString& name, const QColor& colour, QProgressBar** bar, QLabel** value)
{
    QWidget* row = new QWidget(parent);
    QHBoxLayout* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);
    QLabel* label = new QLabel(name, row);
    label->setMinimumWidth(64);
    /* Text never gets cut: the bar gives way instead when the panel is narrow. */
    label->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
    h->addWidget(label);
    *bar = new QProgressBar(row);
    (*bar)->setTextVisible(false);
    (*bar)->setRange(0, 1000);
    (*bar)->setFixedHeight(8);
    (*bar)->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    (*bar)->setMinimumWidth(24);
    /* Track from the OpenRGB theme (window colour moved toward the text colour), so it fits
       light and dark themes alike. */
    const QPalette pal = parent->palette();
    const QColor track = PluginUiBlendColors(pal.color(QPalette::Window), pal.color(QPalette::WindowText), 0.18f);
    (*bar)->setStyleSheet(QStringLiteral("QProgressBar { border: none; border-radius: 4px; background: %1; }"
                                         "QProgressBar::chunk { border-radius: 4px; background: %2; }")
                              .arg(track.name(), colour.name()));
    h->addWidget(*bar, 1);
    *value = new QLabel(row);
    (*value)->setMinimumWidth(56);
    (*value)->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    (*value)->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
    h->addWidget(*value);
    return row;
}

static QString Dot(bool on, const QString& text, const QString& tip)
{
    return QStringLiteral("<span title=\"%3\" style=\"color:%1\">●</span> %2")
        .arg(on ? QStringLiteral("#3fbf5f") : QStringLiteral("#7a7a7a"), text, tip);
}

static QString Num(float v)
{
    return std::fabs(v - std::round(v)) < 0.05f ? QString::number((int)std::lround(v)) : QString::number(v, 'f', 1);
}

MinecraftStatusCard::MinecraftStatusCard(QWidget* parent)
    : QWidget(parent)
{
    QVBoxLayout* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(6);

    QFrame* card = new QFrame(this);
    QVBoxLayout* v = new QVBoxLayout(card);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(4);

    title_ = new QLabel(card);
    QFont tf = title_->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() * 1.15);
    title_->setFont(tf);
    v->addWidget(title_);
    title_->hide(); /* the layer card's chip and this section's summary say it */

    lights_ = new QLabel(card);
    lights_->setTextFormat(Qt::RichText);
    lights_->setWordWrap(true);
    v->addWidget(lights_);

    sdk_hint_ = new QLabel(tr("The mod connects through OpenRGB's SDK server (port 6742 on this computer). "
                              "If nothing arrives, open OpenRGB's SDK Server tab and press Start Server, "
                              "or start OpenRGB with --server."),
                           card);
    sdk_hint_->setWordWrap(true);
    PluginUiApplyMutedSecondaryLabel(sdk_hint_);
    sdk_hint_->setVisible(false);
    v->addWidget(sdk_hint_);

    v->addWidget(StatRow(card, tr("Health"), QColor(220, 60, 60), &health_, &health_text_));
    v->addWidget(StatRow(card, tr("Hunger"), QColor(220, 150, 60), &hunger_, &hunger_text_));
    air_row_ = StatRow(card, tr("Air"), QColor(80, 160, 230), &air_, &air_text_);
    v->addWidget(air_row_);
    durability_row_ = StatRow(card, tr("Tool"), QColor(120, 200, 120), &durability_, &durability_text_);
    v->addWidget(durability_row_);

    room_ = new QLabel(card);
    room_->setWordWrap(true);
    PluginUiApplyMutedSecondaryLabel(room_);
    v->addWidget(room_);
    /* Each link as a meter toward what it should reach (theme highlight; amber when far short). */
    meters_ = new QWidget(card);
    QVBoxLayout* mv = new QVBoxLayout(meters_);
    mv->setContentsMargins(0, 2, 0, 0);
    mv->setSpacing(3);
    const QColor accent = card->palette().color(QPalette::Highlight);
    QWidget* game_row = StatRow(meters_, tr("Game"), accent, &game_meter_, &game_meter_text_);
    game_row->setToolTip(tr("How smoothly Minecraft is running (frames per second).\n"
                            "The bar compares it with its best this session."));
    mv->addWidget(game_row);
    pics_row_ = StatRow(meters_, tr("Look-around"), accent, &pics_meter_, &pics_meter_text_);
    mv->addWidget(pics_row_);
    QWidget* vitals_row = StatRow(meters_, tr("Player data"), accent, &vitals_meter_, &vitals_meter_text_);
    vitals_row->setToolTip(tr("Health, hunger and position coming from the game each second.\n"
                              "The bar turns red if many messages arrive broken."));
    mv->addWidget(vitals_row);
    QWidget* room_row = StatRow(meters_, tr("Room colours"), accent, &room_meter_, &room_meter_text_);
    room_row->setToolTip(tr("Room Ambilight colours arriving from the game each second,\n"
                            "and how far behind the game they are."));
    mv->addWidget(room_row);
    led_row_ = StatRow(meters_, tr("Your LEDs"), accent, &led_meter_, &led_meter_text_);
    mv->addWidget(led_row_);
    for(QLabel* l : {game_meter_text_, pics_meter_text_, vitals_meter_text_, room_meter_text_, led_meter_text_})
    {
        l->setMinimumWidth(96);
        l->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred); /* the bar gives way, not the text */
    }
    v->addWidget(meters_);

    outer->addWidget(card);

    log_ = new QListWidget(this);
    log_->setFixedHeight(96);
    log_->hide(); /* shown once something happens */
    log_->setSelectionMode(QAbstractItemView::NoSelection);
    log_->setFocusPolicy(Qt::NoFocus);
    log_->setToolTip(tr("What happened: the mod connecting or dropping out, damage taken, Room Ambilight "
                        "setting changes. Newest first."));
    outer->addWidget(log_);

    timer_ = new QTimer(this);
    timer_->setInterval(250);
    connect(timer_, &QTimer::timeout, this, &MinecraftStatusCard::refresh);
    refresh();
    timer_->start(1000);
}

void MinecraftStatusCard::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refresh();
    timer_->start(250);
}

void MinecraftStatusCard::hideEvent(QHideEvent* event)
{
    /* Folded: keep the section summary current, just less often. */
    timer_->start(1000);
    QWidget::hideEvent(event);
}

void MinecraftStatusCard::log(const QString& text, bool warn)
{
    QListWidgetItem* item = new QListWidgetItem(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")) + QStringLiteral("  ")
                                     + text);
    if(warn)
    {
        item->setForeground(QColor(235, 110, 90));
    }
    log_->insertItem(0, item);
    log_->show();
    while(log_->count() > 100)
    {
        delete log_->takeItem(log_->count() - 1);
    }
}

void MinecraftStatusCard::refresh()
{
    const unsigned long long now = SteadyMs();
    const GameTelemetryBridge::TelemetrySnapshot t = GameTelemetryBridge::GetTelemetrySnapshot();
    const GameTelemetryBridge::LiveRates r = GameTelemetryBridge::GetLiveRates();

    /* ---- link ---- */
    const bool telemetry_fresh = t.last_event_ms > 0 && now - t.last_event_ms < 2000;
    const bool room_fresh = r.room_last_ms > 0 && now - r.room_last_ms < 1500;
    RoomSampleFrameProtocol::ConfigHeader cfg{};
    const bool have_cfg = RoomSampleConfigPublisher::GetLastPublishedConfig(cfg);
    std::uint32_t led_texels = 0;
    if(have_cfg)
    {
        std::memcpy(&led_texels, cfg.reserved + RoomSampleFrameProtocol::kReservedImportantCountOffset, sizeof(led_texels));
    }
    std::uint32_t six_size = 0;
    if(have_cfg)
    {
        std::memcpy(&six_size, cfg.reserved + RoomSampleFrameProtocol::kReservedSixViewSizeOffset, sizeof(six_size));
    }
    const QString source_text = tr("six game pictures (%1 px)").arg(six_size);

    const int link = telemetry_fresh || room_fresh ? 1 : (seen_link_ == 1 || seen_link_ == 2 ? 2 : 0);
    if(link != seen_link_)
    {
        if(link == 1)
        {
            log(tr("Minecraft mod connected"));
        }
        else if(link == 2)
        {
            log(tr("Minecraft mod stopped sending (left the world, paused or closed)"), true);
        }
        seen_link_ = link;
    }
    title_->setText(link == 1 ? tr("Minecraft — in game") : link == 2 ? tr("Minecraft — not sending")
                                                                          : tr("Minecraft — waiting for the mod"));
    const QString summary = link == 1 ? tr("In game") : link == 2 ? tr("Not sending") : tr("Waiting for the mod");
    if(summary != last_summary_)
    {
        last_summary_ = summary;
        emit summaryChanged(summary);
    }
    sdk_hint_->setVisible(link == 0);
    lights_->setText(Dot(telemetry_fresh, tr("Mod link"), tr("Vitals and position through OpenRGB's SDK server")) +
                     QStringLiteral("&nbsp;&nbsp;&nbsp;") +
                     Dot(room_fresh, tr("Room Ambilight"), tr("Room Ambilight frames from the mod")) +
                     QStringLiteral("&nbsp;&nbsp;&nbsp;") +
                     Dot(have_cfg && room_fresh, tr("Game pictures"),
                         tr("Every LED from six pictures the game draws around you")));

    /* ---- vitals ---- */
    const bool vitals = t.has_health_state && telemetry_fresh;
    const auto set_bar = [](QProgressBar* bar, QLabel* text, float v, float max, bool on) {
        const float m = std::max(max, 1e-3f);
        bar->setValue(on ? (int)std::lround(std::clamp(v / m, 0.0f, 1.0f) * 1000.0f) : 0);
        text->setText(on ? QStringLiteral("%1 / %2").arg(Num(v), Num(max)) : QStringLiteral("—"));
    };
    set_bar(health_, health_text_, t.health, t.health_max, vitals);
    set_bar(hunger_, hunger_text_, t.hunger, t.hunger_max, vitals);
    /* Air and tool only when they matter (under water, holding something that wears). */
    const bool air_used = vitals && t.air < t.air_max - 0.5f;
    air_row_->setVisible(air_used);
    set_bar(air_, air_text_, t.air, t.air_max, air_used);
    const bool tool = vitals && t.has_item_durability;
    durability_row_->setVisible(tool);
    set_bar(durability_, durability_text_, t.item_durability, t.item_durability_max, tool);

    if(t.has_damage_event && t.damage_received_ms != 0 && t.damage_received_ms != seen_damage_ms_)
    {
        if(seen_damage_ms_ != 0)
        {
            log(tr("Took %1 damage").arg(Num(t.damage_amount)), true);
        }
        seen_damage_ms_ = t.damage_received_ms;
    }

    /* ---- Room Ambilight ---- */
    if(have_cfg && (seen_room_first_ || cfg.config_id != seen_room_config_))
    {
        if(!seen_room_first_)
        {
            log(tr("Room Ambilight settings sent: %1, %2 LED directions")
                    .arg(source_text)
                    .arg(led_texels));
        }
        seen_room_config_ = cfg.config_id;
        seen_room_first_ = false;
    }
    if(!have_cfg)
    {
        room_->setText(tr("Room Ambilight: not in the effect stack"));
    }
    else
    {
        QString line = tr("Room Ambilight: %1 · %2 LED directions")
                           .arg(source_text)
                           .arg(led_texels);
        if(std::fabs(cfg.heading_offset_deg) > 0.05f)
        {
            line += tr(" · facing %1°").arg(cfg.heading_offset_deg, 0, 'f', 0);
        }
        room_->setText(line);
    }

    /* ---- meters: rates about once a second, details in the tooltip ---- */
    unsigned int total = 0;
    unsigned int valid = 0;
    unsigned int errors = 0;
    std::string source;
    std::string type;
    GameTelemetryBridge::GetStats(total, valid, errors, source, type);
    const QColor accent = palette().color(QPalette::Highlight);
    const QColor amber(230, 160, 50);
    const QColor bad(220, 80, 70);
    const QPalette pal = palette();
    const QColor track = PluginUiBlendColors(pal.color(QPalette::Window), pal.color(QPalette::WindowText), 0.18f);
    const auto paint = [&track](QProgressBar* bar, const QColor& c) {
        /* Restyling re-polishes the widget: only when the colour actually changes. */
        const QString key = track.name() + c.name();
        if(bar->property("mc_meter_style").toString() == key)
        {
            return;
        }
        bar->setProperty("mc_meter_style", key);
        bar->setStyleSheet(QStringLiteral("QProgressBar { border: none; border-radius: 4px; background: %1; }"
                                          "QProgressBar::chunk { border-radius: 4px; background: %2; }")
                               .arg(track.name(), c.name()));
    };
    const auto meter = [&](QProgressBar* bar, QLabel* text, double value, double target, const QString& shown, bool live,
                           bool failing) {
        const double frac = target > 0.0 ? std::clamp(value / target, 0.0, 1.0) : 0.0;
        bar->setValue(live ? (int)std::lround(frac * 1000.0) : 0);
        paint(bar, failing ? bad : (live && frac < 0.25 ? amber : accent));
        text->setText(live ? shown : tr("idle"));
    };
    if(rates_ms_ == 0 || now - rates_ms_ >= 1000)
    {
        if(rates_ms_ > 0 && led_meter_)
        {
            const double secs = (double)(now - rates_ms_) / 1000.0;
            const double led_fps = (double)(r.led_frames - rates_led_) / secs;
            const double room_fps = (double)(r.room_frames - rates_room_) / secs;
            const double msg_ps = (double)((unsigned long long)total - rates_msgs_) / secs;
            /* Targets: vitals and room against their own recent best (they follow the game's
               tick and frame rate); LEDs against the rate the effect stack aims for. */
            vitals_peak_ = std::max(msg_ps, vitals_peak_ * 0.98);
            room_peak_ = std::max(room_fps, room_peak_ * 0.98);
            const double led_target = 60.0; /* LEDs follow the game pictures, one per frame */
            meter(vitals_meter_, vitals_meter_text_, msg_ps, vitals_peak_, tr("%1 a second").arg(msg_ps, 0, 'f', 0),
                  telemetry_fresh, errors > 0 && total > 0 && errors * 10u > total);
            QString room_text = tr("%1 a second").arg(room_fps, 0, 'f', 0);
            if(r.room_delay_ms >= 0)
            {
                room_text += tr(", %1 ms late").arg(r.room_delay_ms);
            }
            meter(room_meter_, room_meter_text_, room_fps, room_peak_, room_text, room_fresh, false);
            meter(led_meter_, led_meter_text_, led_fps, led_target,
                  tr("%1 of %2 a second").arg(led_fps, 0, 'f', 0).arg(led_target, 0, 'f', 0), led_fps > 0.5, false);
            led_row_->setToolTip(tr("How often your real LEDs get new colours (aiming for %1 a second).\n"
                                    "One update takes %2 ms.")
                                     .arg(led_target, 0, 'f', 0)
                                     .arg(r.led_frame_ms, 0, 'f', r.led_frame_ms < 10.0 ? 1 : 0));
            /* Game: its own frame rate against its recent best. Pictures: extra
               pictures per second against the frame rate (one per frame is the aim), with the
               time each takes and the data copied back from the graphics card. */
            game_peak_ = std::max((double)r.game_fps, game_peak_ * 0.98);
            meter(game_meter_, game_meter_text_, r.game_fps, game_peak_, tr("%1 fps").arg(r.game_fps),
                  room_fresh && r.game_fps > 0, false);
            const double per_side = r.six_views_per_sec / 6.0;
            meter(pics_meter_, pics_meter_text_, r.six_views_per_sec, std::max(1, r.game_fps),
                  tr("each side %1\u00D7 a second").arg(per_side, 0, 'f', per_side < 10.0 ? 1 : 0),
                  room_fresh && r.six_views_per_sec > 0, false);
            pics_row_->setToolTip(tr("The game draws six views around you (one per frame, in turn) so every LED\n"
                                     "shows what is really in its direction. Each view takes %1 ms of game time;\n"
                                     "%2 MB a second comes back from the graphics card.")
                                      .arg(r.six_view_ms, 0, 'f', r.six_view_ms < 10.0 ? 1 : 0)
                                      .arg(r.six_read_kbps / 1024.0, 0, 'f', 1));
        }
        rates_ms_ = now;
        rates_led_ = r.led_frames;
        rates_room_ = r.room_frames;
        rates_msgs_ = total;
    }

}
