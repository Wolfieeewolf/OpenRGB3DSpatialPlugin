// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperStatusCard.h"
#include "ui_GameWrapperStatusCard.h"
#include "PluginCard.h"
#include "PluginTheme.h"
#include "PluginUiUtils.h"

#include <QHostAddress>
#include <QLabel>
#include <QProgressBar>
#include <QTcpSocket>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace
{

unsigned long long SteadyMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void PaintBar(QProgressBar* bar, const QColor& track, const QColor& fill)
{
    if(!bar)
        return;
    const QString key = track.name() + fill.name();
    if(bar->property("gwBarKey").toString() == key)
        return;
    bar->setProperty("gwBarKey", key);
    bar->setStyleSheet(QStringLiteral("QProgressBar { border: none; border-radius: 4px; background: %1; }"
                                      "QProgressBar::chunk { border-radius: 4px; background: %2; }")
                           .arg(track.name(), fill.name()));
}

QString Dot(bool on, const QString& text, const QString& tip)
{
    return QStringLiteral("<span title=\"%3\" style=\"color:%1\">●</span> %2")
        .arg(on ? QStringLiteral("#3fbf5f") : QStringLiteral("#7a7a7a"), text, tip.toHtmlEscaped());
}

QString FeedTitle(const QString& feed, const QString& game, const QString& vendor)
{
    if(feed == QLatin1String("idle") || (game.isEmpty() && vendor.isEmpty()))
        return QStringLiteral("Waiting for a game");
    const QString who = !game.isEmpty() ? game : vendor;
    if(feed == QLatin1String("live"))
        return QStringLiteral("%1 — live").arg(who);
    if(feed == QLatin1String("hold"))
        return QStringLiteral("%1 — holding").arg(who);
    if(feed == QLatin1String("start"))
        return QStringLiteral("%1 — starting").arg(who);
    return who;
}

} // namespace

GameWrapperStatusCard::GameWrapperStatusCard(QWidget* parent)
    : QWidget(parent)
    , ui_(new Ui::GameWrapperStatusCard)
{
    ui_->setupUi(this);

    dots_ = ui_->dotsLabel;
    sdk_hint_ = ui_->sdkHintLabel;
    quality_bar_ = ui_->qualityBar;
    quality_text_ = ui_->qualityText;
    rate_bar_ = ui_->rateBar;
    rate_text_ = ui_->rateText;

    PluginUiApplyMutedSecondaryLabel(sdk_hint_);
    quality_bar_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    quality_bar_->setMinimumWidth(24);
    rate_bar_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    rate_bar_->setMinimumWidth(24);

    /* PluginCard owns header chrome; move Designer body into card->body(). */
    card_ = new PluginCard(this);
    card_->setTitle(QStringLiteral("Link"));
    card_->setSubtitle(QStringLiteral("OpenRGB SDK feed"));
    card_->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);

    QWidget* body = ui_->bodyContent;
    if(QVBoxLayout* outer = ui_->outerLayout)
        outer->removeWidget(body);
    body->setParent(card_);
    card_->body()->addWidget(body);
    if(QVBoxLayout* outer = ui_->outerLayout)
        outer->addWidget(card_);

    setState(QStringLiteral("idle"), QString(), QString(), 0, 0);
}

GameWrapperStatusCard::~GameWrapperStatusCard()
{
    delete ui_;
}

void GameWrapperStatusCard::setModeHint(const QString& tip)
{
    if(card_)
        card_->setToolTip(tip);
}

bool GameWrapperStatusCard::probeSdkServer()
{
    const unsigned long long now = SteadyMs();
    if(sdk_probe_ms_ != 0 && now - sdk_probe_ms_ < 2000)
        return sdk_server_up_;
    sdk_probe_ms_ = now;

    QTcpSocket sock;
    sock.connectToHost(QHostAddress::LocalHost, 6742);
    sdk_server_up_ = sock.waitForConnected(80);
    if(sdk_server_up_)
    {
        sock.disconnectFromHost();
        if(sock.state() != QAbstractSocket::UnconnectedState)
            sock.waitForDisconnected(50);
    }
    return sdk_server_up_;
}

void GameWrapperStatusCard::setState(const QString& feed,
                                     const QString& vendor,
                                     const QString& game,
                                     unsigned packets_ok,
                                     unsigned packets_err)
{
    if(!card_ || !dots_ || !sdk_hint_ || !quality_bar_ || !quality_text_ || !rate_bar_ || !rate_text_)
        return;

    const bool sdk_ok = probeSdkServer();
    const bool live = feed == QLatin1String("live");
    const bool hold = feed == QLatin1String("hold");
    const bool active = live || hold || feed == QLatin1String("start");

    card_->setTitle(FeedTitle(feed, game, vendor));
    if(!vendor.isEmpty() && active)
        card_->setSubtitle(vendor);
    else
        card_->setSubtitle(QStringLiteral("OpenRGB SDK feed"));

    PluginTheme::Status chip = PluginTheme::Status::Off;
    QString chip_text = QStringLiteral("Idle");
    if(!sdk_ok)
    {
        chip = PluginTheme::Status::Warning;
        chip_text = QStringLiteral("No SDK");
    }
    else if(live)
    {
        chip = PluginTheme::Status::Active;
        chip_text = QStringLiteral("Live");
    }
    else if(hold)
    {
        chip = PluginTheme::Status::Warning;
        chip_text = QStringLiteral("Hold");
    }
    else if(feed == QLatin1String("start"))
    {
        chip = PluginTheme::Status::Active;
        chip_text = QStringLiteral("Start");
    }
    else
    {
        chip = PluginTheme::Status::Active;
        chip_text = QStringLiteral("Ready");
    }
    card_->setStatus(chip_text, chip);

    const QString feed_tip = live   ? QStringLiteral("Lighting packets arriving now")
                             : hold ? QStringLiteral("Last look held while the feed is quiet")
                             : feed == QLatin1String("start")
                                 ? QStringLiteral("A game just connected")
                                 : QStringLiteral("No game driving the room");
    const QString sdk_tip =
        sdk_ok ? QStringLiteral("SDK server running on port 6742")
               : QStringLiteral("SDK server not running — start it in OpenRGB’s SDK Server tab (port 6742)");
    dots_->setText(
        Dot(sdk_ok, QStringLiteral("SDK"), sdk_tip) +
        QStringLiteral("&nbsp;&nbsp;&nbsp;") +
        Dot(active, live ? QStringLiteral("Live") : hold ? QStringLiteral("Hold") : QStringLiteral("Feed"),
            feed_tip) +
        QStringLiteral("&nbsp;&nbsp;&nbsp;") +
        Dot(!vendor.isEmpty() && active, vendor.isEmpty() ? QStringLiteral("Vendor") : vendor,
            QStringLiteral("Which lighting system the game is talking")));

    sdk_hint_->setText(
        QStringLiteral("SDK server not running. Open OpenRGB’s SDK Server tab and press Start Server (port 6742)."));
    sdk_hint_->setVisible(!sdk_ok);

    const QPalette pal = palette();
    const QColor track = PluginUiBlendColors(pal.color(QPalette::Window), pal.color(QPalette::WindowText), 0.18f);
    const QColor accent = pal.color(QPalette::Highlight);
    const QColor amber(230, 160, 50);
    const QColor bad(220, 80, 70);

    const unsigned total = packets_ok + packets_err;
    float quality = 1.0f;
    if(total > 0)
        quality = (float)packets_ok / (float)total;
    quality_bar_->setValue(total > 0 ? (int)std::lround(std::clamp(quality, 0.0f, 1.0f) * 1000.0f) : 0);
    quality_text_->setText(total > 0 ? QStringLiteral("%1%").arg((int)std::lround(quality * 100.0f))
                                     : QStringLiteral("—"));
    QColor qfill = accent;
    if(total > 0 && quality < 0.85f)
        qfill = quality < 0.5f ? bad : amber;
    PaintBar(quality_bar_, track, qfill);

    const unsigned long long now = SteadyMs();
    if(rate_ms_ == 0)
    {
        rate_ms_ = now;
        packets_ok_at_rate_ = packets_ok;
    }
    else if(now > rate_ms_ + 400)
    {
        const double dt = (double)(now - rate_ms_) / 1000.0;
        if(dt > 0.05 && packets_ok >= packets_ok_at_rate_)
            rate_pps_ = (double)(packets_ok - packets_ok_at_rate_) / dt;
        else if(!active)
            rate_pps_ = 0.0;
        rate_ms_ = now;
        packets_ok_at_rate_ = packets_ok;
        if(rate_pps_ > rate_peak_)
            rate_peak_ = rate_pps_;
    }
    if(!active)
        rate_pps_ = 0.0;
    const double peak = std::max(rate_peak_, 1.0);
    rate_bar_->setValue(active ? (int)std::lround(std::clamp(rate_pps_ / peak, 0.0, 1.0) * 1000.0) : 0);
    rate_text_->setText(active && rate_pps_ > 0.05
                            ? QStringLiteral("%1 /s").arg(rate_pps_, 0, 'f', rate_pps_ >= 10.0 ? 0 : 1)
                            : QStringLiteral("—"));
    PaintBar(rate_bar_, track, accent);
}
