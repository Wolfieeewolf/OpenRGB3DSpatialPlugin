// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

/** Clears the room when a wrapped game exits, crashed or not (names: gw_session_catalog.txt). */
class GameWrapperSessionMonitor : public QObject
{
    Q_OBJECT

public:
    explicit GameWrapperSessionMonitor(QObject* parent = nullptr);

    void start(int interval_ms);
    void stop();

private slots:
    void poll();

private:
    void loadCatalog();
    bool loadCatalogFile(const QString& path);
    QSet<QString> runningGames() const;

    QTimer timer_;
    QSet<QString> catalog_; /**< exe names, lower case */
    QSet<QString> running_;
};
