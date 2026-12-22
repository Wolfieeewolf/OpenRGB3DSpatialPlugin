// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperStatusCard.h"
#include "ui_GameWrapperStatusCard.h"
#include "PluginCard.h"
#include "PluginMeterBar.h"
#include "PluginTheme.h"

#include <QHostAddress>
#include <QLabel>
#include <QTcpSocket>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <cmath>

static unsigned long long SteadyMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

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

    /* The SDK server warning lives in the panel's banner, once; not repeated here. */
    sdk_line_->hide();

    /* PluginCard owns header chrome; move Designer body into card->body(). */
    card_ = new PluginCard(this);
    card_->setTitle(QStringLiteral("Signal"));
    card_->setSubtitle(QStringLiteral("How well the game's lighting reaches the plugin"));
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
    /* OpenRGB logs every check as a failed client: ask rarely once the server is known to be on. */
    const unsigned long long every_ms = (sdk_known_ && sdk_server_up_) ? 30000 : 2000;
    if(sdk_probe_ms_ == 0 || now - sdk_probe_ms_ >= every_ms)
    {
        sdk_probe_ms_ = now;
        startSdkProbe();
    }
    return sdk_known_ ? sdk_server_up_ : true;
}

void GameWrapperStatusCard::startSdkProbe()
{
    if(!probe_)
    {
        probe_ = new QTcpSocket(this);
        connect(probe_, &QTcpSocket::connected, this, [this]() {
            sdk_server_up_ = true;
            sdk_known_ = true;
            probe_->abort();
        });
        connect(probe_, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
            sdk_server_up_ = false;
            sdk_known_ = true;
            probe_->abort();
        });
    }
    if(probe_->state() != QAbstractSocket::UnconnectedState)
        return; /* the last check is still on its way */
    probe_->connectToHost(QHostAddress::LocalHost, 6742);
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
        card_->setStatus(QStringLiteral("No signal"), PluginTheme::Status::Off);
    else if(live)
        card_->setStatus(QStringLiteral("Live"), PluginTheme::Status::Active);
    else if(active)
        card_->setStatus(QStringLiteral("Quiet"), PluginTheme::Status::Warning);
    else
        card_->setStatus(QStringLiteral("Ready"), PluginTheme::Status::Off);

    const unsigned total = packets_ok + packets_err;
    float quality = 1.0f;
    if(total > 0)
        quality = (float)packets_ok / (float)total;
    quality_bar_->setFraction(total > 0 ? quality : 0.0);
    quality_text_->setText(total > 0 ? QStringLiteral("%1%").arg((int)std::lround(quality * 100.0f))
                                     : QStringLiteral("—"));
    PluginMeterBar::Tone tone = PluginMeterBar::Tone::Normal;
    if(total > 0 && quality < 0.85f)
        tone = quality < 0.5f ? PluginMeterBar::Tone::Bad : PluginMeterBar::Tone::Low;
    quality_bar_->setTone(tone);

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
    rate_bar_->setFraction(active ? rate_pps_ / peak : 0.0);
    rate_text_->setText(active && rate_pps_ > 0.05
                            ? QStringLiteral("%1 /s").arg(rate_pps_, 0, 'f', rate_pps_ >= 10.0 ? 0 : 1)
                            : QStringLiteral("—"));
}
