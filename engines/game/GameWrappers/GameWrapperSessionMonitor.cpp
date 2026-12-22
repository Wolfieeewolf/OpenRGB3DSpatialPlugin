// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperSessionMonitor.h"
#include "Game/GameLightingBridge.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <algorithm>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
#endif

GameWrapperSessionMonitor::GameWrapperSessionMonitor(QObject* parent)
    : QObject(parent)
{
    timer_.setTimerType(Qt::CoarseTimer);
    connect(&timer_, &QTimer::timeout, this, &GameWrapperSessionMonitor::poll);
    loadCatalog();
}

GameWrapperSessionMonitor::~GameWrapperSessionMonitor()
{
    forgetGames();
}

void GameWrapperSessionMonitor::start(int interval_ms)
{
    timer_.start(interval_ms);
}

void GameWrapperSessionMonitor::stop()
{
    timer_.stop();
}

bool GameWrapperSessionMonitor::loadCatalogFile(const QString& path)
{
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        return false;
    }

    constexpr qint64 kMaxCatalogBytes = 256 * 1024;
    if(f.size() > kMaxCatalogBytes)
    {
        return false;
    }

    QSet<QString> names;
    QTextStream in(&f);
    while(!in.atEnd())
    {
        const QString name = in.readLine().trimmed().toLower();
        if(!name.isEmpty() && !name.startsWith(QLatin1Char('#')))
        {
            names.insert(name);
        }
    }
    if(names.isEmpty())
    {
        return false;
    }
    catalog_ = names;
    return true;
}

void GameWrapperSessionMonitor::loadCatalog()
{
    /* The user's own list wins over the built-in one. */
    const QString local_appdata = QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"));
    if(!local_appdata.isEmpty() &&
       loadCatalogFile(local_appdata + QStringLiteral("/OpenRGB/game_wrappers/gw_session_catalog.txt")))
    {
        return;
    }
    loadCatalogFile(QStringLiteral(":/game_wrappers/gw_session_catalog.txt"));
}

void GameWrapperSessionMonitor::forgetGames()
{
#ifdef _WIN32
    for(const Game& game : games_)
    {
        if(game.process)
        {
            CloseHandle(game.process);
        }
    }
#endif
    games_.clear();
}

/* Listing every program on the PC takes milliseconds, so it is done once per game; after that
   the game's own process is watched, which costs nothing. */
void GameWrapperSessionMonitor::findGames()
{
#ifdef _WIN32
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(snap == INVALID_HANDLE_VALUE)
    {
        return; /* can't tell: change nothing */
    }

    std::vector<Game> before;
    before.swap(games_);
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for(BOOL more = Process32FirstW(snap, &pe); more; more = Process32NextW(snap, &pe))
    {
        const QString name = QString::fromWCharArray(pe.szExeFile).toLower();
        if(catalog_.contains(name))
        {
            games_.push_back({name, OpenProcess(SYNCHRONIZE, FALSE, pe.th32ProcessID)});
        }
    }
    CloseHandle(snap);

    for(const Game& old : before)
    {
        if(old.process)
        {
            CloseHandle(old.process);
        }
        gameEnded(old.name);
    }
#endif
}

/** Turns the lights off unless another copy of the game still runs. */
void GameWrapperSessionMonitor::gameEnded(const QString& name)
{
    if(std::none_of(games_.begin(), games_.end(), [&name](const Game& game) { return game.name == name; }))
    {
        GameLightingBridge::ClearSnapshot(name.toUtf8().constData());
    }
}

void GameWrapperSessionMonitor::poll()
{
    if(GameLightingBridge::SnapshotAgeMs() == ~0ull)
    {
        /* No game is sending: nothing to turn off. */
        forgetGames();
        source_.clear();
        next_search_ms_ = 0;
        return;
    }

#ifdef _WIN32
    for(std::size_t i = 0; i < games_.size();)
    {
        if(!games_[i].process || WaitForSingleObject(games_[i].process, 0) != WAIT_OBJECT_0)
        {
            ++i;
            continue;
        }
        CloseHandle(games_[i].process);
        const QString name = games_[i].name;
        games_.erase(games_.begin() + (std::ptrdiff_t)i);
        gameEnded(name);
    }
#endif

    const std::string source = GameLightingBridge::GetSnapshot().source;
    const bool unwatched = games_.empty() || std::any_of(games_.begin(), games_.end(),
                                                         [](const Game& game) { return !game.process; });
    const long long now = QDateTime::currentMSecsSinceEpoch();
    if((source != source_ || unwatched) && now >= next_search_ms_)
    {
        source_ = source;
        next_search_ms_ = now + 5000;
        findGames();
    }
}
