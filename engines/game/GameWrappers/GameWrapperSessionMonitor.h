// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include <string>
#include <vector>

/** Clears the room when a wrapped game exits, crashed or not (names: gw_session_catalog.txt). */
class GameWrapperSessionMonitor : public QObject
{
    Q_OBJECT

public:
    explicit GameWrapperSessionMonitor(QObject* parent = nullptr);
    ~GameWrapperSessionMonitor() override;

    void start(int interval_ms);
    void stop();

private slots:
    void poll();

private:
    void loadCatalog();
    bool loadCatalogFile(const QString& path);
    void findGames();
    void gameEnded(const QString& name);
    void forgetGames();

    struct Game
    {
        QString name;
        void* process = nullptr; /**< null when Windows does not let us watch it */
    };

    QTimer timer_;
    QSet<QString> catalog_; /**< exe names, lower case */
    std::vector<Game> games_;
    std::string source_; /**< who sent the lights when we last looked */
    long long next_search_ms_ = 0;
};
