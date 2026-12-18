// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QObject>
#include <QString>
#include <cstdint>

class QTcpServer;
class QTcpSocket;
class QTimer;

/**
 * In-plugin CS2 Game State Integration listener.
 * Valve GSI POSTs JSON to loopback; we pack GW01 and call GameLightingBridge::IngestFrame
 * (same path as OpenRGB SDK pkt 12). No external Python bridge.
 */
class Cs2GsiListener : public QObject
{
    Q_OBJECT

public:
    static constexpr quint16 kDefaultPort = 32123;
    static constexpr const char* kSource = "gs:cs2";
    static constexpr const char* kCfgFileName = "gamestate_integration_openrgb.cfg";

    explicit Cs2GsiListener(QObject* parent = nullptr);
    ~Cs2GsiListener() override;

    bool Start(quint16 port = kDefaultPort, QString* error = nullptr);
    void Stop();
    bool isListening() const { return listening_; }
    quint16 port() const { return port_; }

    QString lastEvent() const { return last_event_; }
    unsigned posts() const { return posts_; }
    QString statusLine() const;

    /** Find CS2 `game/csgo/cfg` (Steam libraries). Empty if not found. */
    static QString FindCs2CfgDir();
    /** Write / remove GSI cfg pointing at localhost:@p port. */
    static bool InstallCfg(const QString& cfg_dir, quint16 port, QString* error = nullptr);
    static bool UninstallCfg(const QString& cfg_dir, QString* error = nullptr);
    static QString CfgContents(quint16 port);

signals:
    void statusChanged();

private:
    void onNewConnection();
    void readSocket(QTcpSocket* socket);
    void handleHttp(QTcpSocket* socket, const QByteArray& raw);
    void pushColour(int r, int g, int b, const QString& event);
    void endSessionIfOurs();
    void checkIdle();

    static void colourFromGsi(const QByteArray& json, int& r, int& g, int& b, QString& event);

    QTcpServer* server_ = nullptr;
    QTimer* idle_timer_ = nullptr;
    bool listening_ = false;
    quint16 port_ = kDefaultPort;
    std::uint32_t sequence_ = 1;
    qint64 last_post_ms_ = 0;
    bool session_open_ = false;
    QString last_event_ = QStringLiteral("IDLE");
    unsigned posts_ = 0;
    int last_r_ = -1;
    int last_g_ = -1;
    int last_b_ = -1;
};
