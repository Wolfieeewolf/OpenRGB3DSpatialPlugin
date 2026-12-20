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

} // namespace

GameWrapperStatusCard::GameWrapperStatusCard(QWidget* parent)
    : QWidget(parent)
    , ui_(new Ui::GameWrapperStatusCard)
{
    ui_->setupUi(this);

    sdk_line_ = ui_->sdkLabel;
    quality_bar_ = ui_->qualityBar;
    quality_text_ = ui_->qualityText;
    rate_bar_ = ui_->rateBar;
    rate_text_ = ui_->rateText;

    PluginUiApplyMutedSecondaryLabel(sdk_line_);
    quality_bar_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    quality_bar_->setMinimumWidth(24);
    rate_bar_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    rate_bar_->setMinimumWidth(24);

    /* PluginCard owns header chrome; move Designer body into card->body(). */
    card_ = new PluginCard(this);
    card_->setTitle(QStringLiteral("Details"));
    card_->setSubtitle(QStringLiteral("Signal from the game"));
    card_->setStatus(QStringLiteral("Idle"), PluginTheme::Status::Off);

    QWidget* body = ui_->bodyContent;
    if(QVBoxLayout* outer = ui_->outerLayout)
        outer->removeWidget(body);
    body->setParent(card_);
    card_->body()->addWidget(body);
    if(QVBoxLayout* outer = ui_->outerLayout)
        outer->addWidget(card_);

    setState(QStringLiteral("idle"), 0, 0);
}

GameWrapperStatusCard::~GameWrapperStatusCard()
{
    delete ui_;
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

void GameWrapperStatusCard::setState(const QString& feed, unsigned packets_ok, unsigned packets_err)
{
    if(!card_ || !sdk_line_ || !quality_bar_ || !quality_text_ || !rate_bar_ || !rate_text_)
        return;

    const bool sdk_ok = probeSdkServer();
    const bool live = feed == QLatin1String("live");
    const bool hold = feed == QLatin1String("hold");
    const bool active = live || hold || feed == QLatin1String("start");

    if(!sdk_ok)
        card_->setStatus(QStringLiteral("SDK off"), PluginTheme::Status::Warning);
    else if(live)
        card_->setStatus(QStringLiteral("Live"), PluginTheme::Status::Active);
    else if(active)
        card_->setStatus(QStringLiteral("Quiet"), PluginTheme::Status::Warning);
    else
        card_->setStatus(QStringLiteral("Ready"), PluginTheme::Status::Off);

    sdk_line_->setText(sdk_ok ? QStringLiteral("SDK server on (port 6742)")
                              : QStringLiteral("SDK server off: games can't reach the plugin. "
                                               "Turn it on in OpenRGB's SDK Server tab."));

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
