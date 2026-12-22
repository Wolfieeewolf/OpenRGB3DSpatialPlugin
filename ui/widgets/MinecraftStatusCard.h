// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QWidget>

class QLabel;
class QListWidget;
class PluginMeterBar;
class QTimer;

/** Top of every Minecraft effect panel: is the mod connected, the player's vitals as bars,
    what Room Ambilight is doing, live rates, and a short log of what happened. Refreshes four
    times a second while shown. */
class MinecraftStatusCard : public QWidget
{
    Q_OBJECT

public:
    explicit MinecraftStatusCard(QWidget* parent = nullptr);

signals:
    /** "In game", "Not sending", "Waiting for the mod" — for the Status section header. */
    void summaryChanged(const QString& summary);

protected:
    void showEvent(class QShowEvent* event) override;
    void hideEvent(class QHideEvent* event) override;

private:
    void refresh();
    void log(const QString& text, bool warn = false);

    QLabel* title_ = nullptr;
    QString last_summary_;
    QLabel* lights_ = nullptr;
    QLabel* sdk_hint_ = nullptr; /* how to start OpenRGB's SDK server, while no mod data arrives */
    PluginMeterBar* health_ = nullptr;
    PluginMeterBar* hunger_ = nullptr;
    PluginMeterBar* air_ = nullptr;
    PluginMeterBar* durability_ = nullptr;
    QLabel* health_text_ = nullptr;
    QLabel* hunger_text_ = nullptr;
    QLabel* air_text_ = nullptr;
    QLabel* durability_text_ = nullptr;
    QWidget* air_row_ = nullptr;
    QWidget* durability_row_ = nullptr;
    QLabel* room_ = nullptr;
    QListWidget* log_ = nullptr;
    QWidget* meters_ = nullptr;
    PluginMeterBar* game_meter_ = nullptr;
    QLabel* game_meter_text_ = nullptr;
    QWidget* pics_row_ = nullptr;
    QWidget* led_row_ = nullptr;
    PluginMeterBar* pics_meter_ = nullptr;
    QLabel* pics_meter_text_ = nullptr;
    double game_peak_ = 0.0;
    PluginMeterBar* vitals_meter_ = nullptr;
    PluginMeterBar* room_meter_ = nullptr;
    PluginMeterBar* led_meter_ = nullptr;
    QLabel* vitals_meter_text_ = nullptr;
    QLabel* room_meter_text_ = nullptr;
    QLabel* led_meter_text_ = nullptr;
    double vitals_peak_ = 0.0;
    double room_peak_ = 0.0;
    unsigned long long rates_msgs_ = 0;
    QTimer* timer_ = nullptr;

    /* What the log last saw, so it reports only changes. */
    int seen_link_ = -1; /* -1 unknown, 0 waiting, 1 connected, 2 lost */
    unsigned long long seen_damage_ms_ = 0;
    unsigned int seen_room_config_ = 0;
    bool seen_room_first_ = true; /* the first config is not logged as a change */

    /* Rates between refreshes. */
    unsigned long long rates_ms_ = 0;
    unsigned long long rates_room_ = 0;
    unsigned long long rates_led_ = 0;
};
