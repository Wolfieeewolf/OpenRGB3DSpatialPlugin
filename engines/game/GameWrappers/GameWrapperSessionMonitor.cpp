// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperSessionMonitor.h"
#include "Game/GameLightingBridge.h"

#include <QDir>
#include <QFile>
#include <QTextStream>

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

QSet<QString> GameWrapperSessionMonitor::runningGames() const
{
    QSet<QString> found;
#ifdef _WIN32
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(snap == INVALID_HANDLE_VALUE)
    {
        return running_; /* can't tell: change nothing */
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for(BOOL more = Process32FirstW(snap, &pe); more; more = Process32NextW(snap, &pe))
    {
        const QString name = QString::fromWCharArray(pe.szExeFile).toLower();
        if(catalog_.contains(name))
        {
            found.insert(name);
        }
    }
    CloseHandle(snap);
#endif
    return found;
}

void GameWrapperSessionMonitor::poll()
{
    const QSet<QString> now = runningGames();
    const QSet<QString> ended = running_ - now;
    for(const QString& name : ended)
    {
        GameLightingBridge::ClearSnapshot(name.toUtf8().constData());
    }
    running_ = now;
}
