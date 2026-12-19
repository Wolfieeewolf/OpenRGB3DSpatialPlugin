// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperSessionMonitor.h"
#include "Game/GameLightingBridge.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStringList>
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
    if(catalog_.empty())
        loadCatalog();
    if(interval_ms < 200)
        interval_ms = 200;
    timer_.setInterval(interval_ms);
    if(!timer_.isActive())
        timer_.start();
}

void GameWrapperSessionMonitor::stop()
{
    timer_.stop();
}

bool GameWrapperSessionMonitor::isRunning() const
{
    return timer_.isActive();
}

GameWrapperSessionMonitor::Vendor GameWrapperSessionMonitor::parseVendor(const QString& s)
{
    const QString v = s.toLower();
    if(v == QLatin1String("chroma"))
        return Vendor::Chroma;
    if(v == QLatin1String("ambx"))
        return Vendor::Ambx;
    if(v == QLatin1String("logitech"))
        return Vendor::Logitech;
    if(v == QLatin1String("lightfx"))
        return Vendor::Lightfx;
    if(v == QLatin1String("icue"))
        return Vendor::Icue;
    if(v == QLatin1String("msi"))
        return Vendor::Msi;
    return Vendor::None;
}

bool GameWrapperSessionMonitor::loadCatalogFile(const QString& path)
{
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;

    constexpr qint64 kMaxCatalogBytes = 256 * 1024;
    constexpr std::size_t kMaxEntries = 512;
    if(f.size() < 0 || f.size() > kMaxCatalogBytes)
        return false;

    std::vector<CatalogEntry> out;
    QTextStream in(&f);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    in.setCodec("UTF-8");
#endif
    while(!in.atEnd() && out.size() < kMaxEntries)
    {
        QString line = in.readLine().trimmed();
        if(line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;

        const QStringList parts =
            line.split(QRegularExpression(QStringLiteral("[\\t ]+")), Qt::SkipEmptyParts);
        if(parts.size() < 2)
            continue;

        CatalogEntry e;
        e.exe_lower = parts[0].toLower();
        e.vendor = parseVendor(parts[1]);
        if(e.exe_lower.isEmpty() || e.exe_lower.size() > 128 || e.vendor == Vendor::None)
            continue;
        if(e.exe_lower.contains(QLatin1Char('/')) || e.exe_lower.contains(QLatin1Char('\\')))
            continue;
        out.push_back(e);
    }

    if(out.empty())
        return false;
    catalog_ = std::move(out);
    return true;
}

bool GameWrapperSessionMonitor::loadCatalogResource()
{
    return loadCatalogFile(QStringLiteral(":/game_wrappers/gw_session_catalog.txt"));
}

void GameWrapperSessionMonitor::loadCatalog()
{
    catalog_.clear();

    const QString local_appdata = QDir::fromNativeSeparators(
        QString::fromLocal8Bit(qgetenv("LOCALAPPDATA")));
    if(!local_appdata.isEmpty())
    {
        const QString override_path =
            local_appdata + QStringLiteral("/OpenRGB/game_wrappers/gw_session_catalog.txt");
        if(loadCatalogFile(override_path))
            return;
    }
    if(loadCatalogResource())
        return;

    const struct
    {
        const char* exe;
        Vendor v;
    } kFallback[] = {
        {"biahh.exe", Vendor::Ambx},
        {"overlord.exe", Vendor::Ambx},
        {"racethesun.exe", Vendor::Lightfx},
        {"terraria.exe", Vendor::Logitech},
        {"chernobylgame-win64-shipping.exe", Vendor::Icue},
        {"obduction-win64-shipping.exe", Vendor::Chroma},
        {"cat_quest_ii.exe", Vendor::Chroma},
    };
    for(std::size_t i = 0; i < sizeof(kFallback) / sizeof(kFallback[0]); ++i)
        catalog_.push_back({QString::fromLatin1(kFallback[i].exe), kFallback[i].v});
}

GameWrapperSessionMonitor::ActiveSession GameWrapperSessionMonitor::pickSession() const
{
    ActiveSession none;
#ifdef _WIN32
    if(catalog_.empty())
        return none;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(snap == INVALID_HANDLE_VALUE)
        return none;

    QStringList running;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if(Process32FirstW(snap, &pe))
    {
        do
        {
            running.push_back(QString::fromWCharArray(pe.szExeFile).toLower());
        } while(Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    for(const CatalogEntry& e : catalog_)
    {
        for(const QString& r : running)
        {
            if(r == e.exe_lower)
            {
                ActiveSession hit;
                hit.exe_lower = e.exe_lower;
                hit.vendor = e.vendor;
                return hit;
            }
        }
    }
#else
    (void)catalog_;
#endif
    return none;
}

void GameWrapperSessionMonitor::killAmbxSoftCapture()
{
#ifdef _WIN32
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(snap == INVALID_HANDLE_VALUE)
        return;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if(Process32FirstW(snap, &pe))
    {
        do
        {
            const QString name = QString::fromWCharArray(pe.szExeFile).toLower();
            if(name != QLatin1String("ambx_soft_capture.exe"))
                continue;
            HANDLE proc = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
            if(proc)
            {
                TerminateProcess(proc, 0);
                CloseHandle(proc);
            }
        } while(Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
#endif
}

void GameWrapperSessionMonitor::endSession(const ActiveSession& was)
{
    if(was.vendor == Vendor::Ambx)
        killAmbxSoftCapture();

    const QByteArray exe = was.exe_lower.toUtf8();
    GameLightingBridge::ClearSnapshot(exe.isEmpty() ? nullptr : exe.constData());
}

void GameWrapperSessionMonitor::poll()
{
    const ActiveSession want = pickSession();
    if(want.valid())
    {
        if(active_.valid() && active_.exe_lower != want.exe_lower)
            endSession(active_);
        active_ = want;
        return;
    }

    if(active_.valid())
    {
        endSession(active_);
        active_ = ActiveSession{};
    }
}
