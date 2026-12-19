// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <vector>

/**
 * In-plugin stand-in for gw_session_watch's EndSession path:
 * poll catalogued game exes; when the active one exits → ClearSnapshot.
 * Does not spawn soft helpers (session_watch / install-time soft still optional for that).
 */
class GameWrapperSessionMonitor : public QObject
{
    Q_OBJECT

public:
    explicit GameWrapperSessionMonitor(QObject* parent = nullptr);

    void start(int interval_ms = 500);
    void stop();
    bool isRunning() const;

private slots:
    void poll();

private:
    enum class Vendor
    {
        None = 0,
        Chroma,
        Ambx,
        Logitech,
        Lightfx,
        Icue,
        Msi,
    };

    struct CatalogEntry
    {
        QString exe_lower;
        Vendor vendor = Vendor::None;
    };

    struct ActiveSession
    {
        QString exe_lower;
        Vendor vendor = Vendor::None;
        bool valid() const { return vendor != Vendor::None && !exe_lower.isEmpty(); }
    };

    void loadCatalog();
    bool loadCatalogFile(const QString& path);
    bool loadCatalogResource();
    static Vendor parseVendor(const QString& s);
    ActiveSession pickSession() const;
    void endSession(const ActiveSession& was);
    static void killAmbxSoftCapture();

    QTimer timer_;
    std::vector<CatalogEntry> catalog_;
    ActiveSession active_;
};
