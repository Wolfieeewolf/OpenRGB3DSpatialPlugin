// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QWidget>
#include <QString>

class QLabel;
class PluginMeterBar;
class PluginCard;

namespace Ui {
class GameWrapperStatusCard;
}

/** "Signal" tile under the Game wrapper Live view: how cleanly and how often the game sends.
 *  Also checks, in the background, that OpenRGB's SDK server answers (the panel warns once).
 *  Layout from ui/forms/GameWrapperStatusCard.ui; PluginCard shell mounted in the ctor. */
class GameWrapperStatusCard : public QWidget
{
    Q_OBJECT

public:
    explicit GameWrapperStatusCard(QWidget* parent = nullptr);
    ~GameWrapperStatusCard() override;

    /** @param feed idle | start | hold | live */
    void setState(const QString& feed, unsigned packets_ok, unsigned packets_err);

    /** OpenRGB's SDK server answers on port 6742. Last known answer; a new check starts in
     *  the background at most every 2 s, so this never blocks the UI. True until first known. */
    bool probeSdkServer();

private:
    void startSdkProbe();

    class QTcpSocket* probe_ = nullptr;
    bool sdk_known_ = false;

    Ui::GameWrapperStatusCard* ui_ = nullptr;
    PluginCard* card_ = nullptr;
    QLabel* sdk_line_ = nullptr;
    PluginMeterBar* quality_bar_ = nullptr;
    QLabel* quality_text_ = nullptr;
    PluginMeterBar* rate_bar_ = nullptr;
    QLabel* rate_text_ = nullptr;
    unsigned long long rate_ms_ = 0;
    unsigned packets_ok_at_rate_ = 0;
    double rate_peak_ = 0.0;
    double rate_pps_ = 0.0;
    unsigned long long sdk_probe_ms_ = 0;
    bool sdk_server_up_ = false;
};
