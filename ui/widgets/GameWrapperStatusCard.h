// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QWidget>
#include <QString>

class QLabel;
class QProgressBar;
class PluginCard;

namespace Ui {
class GameWrapperStatusCard;
}

/** Top-of-panel feed status for Game Wrapper Capture — Minecraft-style dots + thin bars.
 *  Layout from ui/forms/GameWrapperStatusCard.ui; PluginCard shell mounted in the ctor. */
class GameWrapperStatusCard : public QWidget
{
    Q_OBJECT

public:
    explicit GameWrapperStatusCard(QWidget* parent = nullptr);
    ~GameWrapperStatusCard() override;

    /** @param feed  idle | start | hold | live
     *  @param vendor short system label (amBX, Chroma, …) or empty when idle
     *  @param game   display name / exe basename, or empty
     */
    void setState(const QString& feed,
                  const QString& vendor,
                  const QString& game,
                  unsigned packets_ok,
                  unsigned packets_err);

    void setModeHint(const QString& tip);

private:
    bool probeSdkServer();

    Ui::GameWrapperStatusCard* ui_ = nullptr;
    PluginCard* card_ = nullptr;
    QLabel* dots_ = nullptr;
    QLabel* sdk_hint_ = nullptr;
    QProgressBar* quality_bar_ = nullptr;
    QLabel* quality_text_ = nullptr;
    QProgressBar* rate_bar_ = nullptr;
    QLabel* rate_text_ = nullptr;
    unsigned long long rate_ms_ = 0;
    unsigned packets_ok_at_rate_ = 0;
    double rate_peak_ = 0.0;
    double rate_pps_ = 0.0;
    unsigned long long sdk_probe_ms_ = 0;
    bool sdk_server_up_ = false;
};
