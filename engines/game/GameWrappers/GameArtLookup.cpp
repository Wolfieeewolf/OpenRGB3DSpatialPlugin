// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameArtLookup.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QDateTime>

#include <functional>

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#include <winver.h>
#ifdef _MSC_VER
#pragma comment(lib, "version.lib")
#endif
#endif

namespace GameArtLookup
{
/** GW01 source is 24 bytes: "amBX:" leaves 18 characters of exe name. */
constexpr int kTruncatedExeLen = 18;

static QString NormPath(const QString& p)
{
    return QDir::cleanPath(QDir::fromNativeSeparators(p)).toLower();
}

static QString ReadText(const QString& path, qint64 max_bytes = 1 << 20)
{
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.read(max_bytes));
}

/** Full path of a running process by exe basename (prefix match when the
 *  wrapper had to cut the name to fit the wire). */
static QString FindRunningExe(const QString& basename)
{
#ifdef _WIN32
    const QString want = basename.toLower();
    const bool prefix = want.size() >= kTruncatedExeLen;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(snap == INVALID_HANDLE_VALUE)
        return {};
    QString found;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for(BOOL ok = Process32FirstW(snap, &pe); ok && found.isEmpty(); ok = Process32NextW(snap, &pe))
    {
        const QString name = QString::fromWCharArray(pe.szExeFile).toLower();
        if(!(name == want || (prefix && name.startsWith(want))))
            continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if(!h)
            continue;
        wchar_t buf[MAX_PATH * 2]{};
        DWORD len = (DWORD)(sizeof(buf) / sizeof(buf[0]));
        if(QueryFullProcessImageNameW(h, 0, buf, &len))
            found = QDir::fromNativeSeparators(QString::fromWCharArray(buf, (int)len));
        CloseHandle(h);
    }
    CloseHandle(snap);
    return found;
#else
    (void)basename;
    return {};
#endif
}

static QString VersionString(const QString& exe, const wchar_t* key)
{
#ifdef _WIN32
    const std::wstring path = QDir::toNativeSeparators(exe).toStdWString();
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
    if(size == 0)
        return {};
    QByteArray data((int)size, 0);
    if(!GetFileVersionInfoW(path.c_str(), 0, size, data.data()))
        return {};
    struct LangCp { WORD lang; WORD cp; };
    LangCp* tr = nullptr;
    UINT tr_len = 0;
    if(!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &tr_len) || tr_len < sizeof(LangCp))
        return {};
    wchar_t sub[128];
    swprintf(sub, 128, L"\\StringFileInfo\\%04x%04x\\%ls", tr[0].lang, tr[0].cp, key);
    wchar_t* val = nullptr;
    UINT val_len = 0;
    if(!VerQueryValueW(data.data(), sub, (void**)&val, &val_len) || !val || val_len == 0)
        return {};
    return QString::fromWCharArray(val).trimmed();
#else
    (void)exe;
    (void)key;
    return {};
#endif
}

/** Folder name, skipping generic build folders (Binaries\Win64 → the game folder). */
static QString FolderName(const QString& exe)
{
    static const QStringList generic = {"bin", "binaries", "win32", "win64", "x64", "x86", "game", "content"};
    QDir d = QFileInfo(exe).dir();
    for(int i = 0; i < 4 && generic.contains(d.dirName().toLower()); ++i)
        if(!d.cdUp())
            break;
    return d.dirName();
}

/* ---- Steam ---------------------------------------------------------------- */

static QString SteamRoot()
{
#ifdef _WIN32
    QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\Valve\\Steam"), QSettings::NativeFormat);
    return QDir::fromNativeSeparators(reg.value(QStringLiteral("SteamPath")).toString());
#else
    return QDir::homePath() + QStringLiteral("/.steam/steam");
#endif
}

static QString FirstImage(const QString& dir, const QStringList& stems)
{
    for(const QString& stem : stems)
    {
        for(const char* ext : {".jpg", ".png"})
        {
            const QString p = dir + QLatin1Char('/') + stem + QLatin1String(ext);
            if(QFileInfo::exists(p))
                return p;
        }
    }
    /* Newer Steam clients keep the art one folder deeper under hashed names. */
    for(const QString& stem : stems)
    {
        QDirIterator it(dir, {stem + QStringLiteral(".*")}, QDir::Files, QDirIterator::Subdirectories);
        if(it.hasNext())
            return it.next();
    }
    return {};
}

static bool TrySteam(GameInfo& g)
{
    const QString lower = g.exe_path.toLower();
    const int at = lower.indexOf(QStringLiteral("/steamapps/common/"));
    if(at < 0)
        return false;
    const QString steamapps = g.exe_path.left(at + (int)qstrlen("/steamapps"));
    const QString rest = g.exe_path.mid(at + (int)qstrlen("/steamapps/common/"));
    const QString installdir = rest.section(QLatin1Char('/'), 0, 0).toLower();

    static const QRegularExpression kv(QStringLiteral("\"(\\w+)\"\\s+\"([^\"]*)\""));
    QString appid, name;
    QDirIterator it(steamapps, {QStringLiteral("appmanifest_*.acf")}, QDir::Files);
    while(it.hasNext() && appid.isEmpty())
    {
        const QString text = ReadText(it.next(), 64 * 1024);
        QString id, nm, dir;
        for(QRegularExpressionMatchIterator m = kv.globalMatch(text); m.hasNext();)
        {
            const QRegularExpressionMatch mm = m.next();
            const QString k = mm.captured(1).toLower();
            if(k == QLatin1String("appid") && id.isEmpty())
                id = mm.captured(2);
            else if(k == QLatin1String("name") && nm.isEmpty())
                nm = mm.captured(2);
            else if(k == QLatin1String("installdir") && dir.isEmpty())
                dir = mm.captured(2);
        }
        if(dir.toLower() == installdir)
        {
            appid = id;
            name = nm;
        }
    }
    g.store = QStringLiteral("Steam");
    if(!name.isEmpty())
        g.name = name;
    if(appid.isEmpty())
        return true;
    const QString cache = SteamRoot() + QStringLiteral("/appcache/librarycache/") + appid;
    g.art_path = FirstImage(cache, {QStringLiteral("library_hero"), QStringLiteral("header")});
    g.art_wide = !g.art_path.isEmpty();
    if(g.art_path.isEmpty())
        g.art_path = FirstImage(cache, {QStringLiteral("library_600x900")});
    return true;
}

/* ---- Game Pass (MicrosoftGame.Config next to the game) -------------------- */

static QString FindUp(const QString& exe, const std::function<bool(const QString&)>& match, int levels)
{
    QDir d = QFileInfo(exe).dir();
    for(int i = 0; i <= levels; ++i)
    {
        for(const QString& f : d.entryList(QDir::Files))
            if(match(f.toLower()))
                return d.filePath(f);
        if(!d.cdUp())
            break;
    }
    return {};
}

static bool TryGamePass(GameInfo& g)
{
    const QString cfg = FindUp(g.exe_path, [](const QString& f) { return f == QLatin1String("microsoftgame.config"); }, 4);
    if(cfg.isEmpty())
        return false;
    const QString text = ReadText(cfg);
    const QString dir = QFileInfo(cfg).absolutePath();
    auto attr = [&](const char* key) {
        const QRegularExpression re(QStringLiteral("\\b%1\\s*=\\s*\"([^\"]*)\"").arg(QLatin1String(key)));
        return re.match(text).captured(1);
    };
    g.store = QStringLiteral("Game Pass");
    const QString name = attr("DefaultDisplayName");
    if(!name.isEmpty() && !name.startsWith(QLatin1String("ms-resource:")))
        g.name = name;
    struct Pick { const char* key; bool wide; };
    for(const Pick& p : {Pick{"SplashScreenImage", true}, Pick{"Square480x480Logo", false},
                         Pick{"Square150x150Logo", false}, Pick{"StoreLogo", false}})
    {
        const QString rel = attr(p.key);
        if(rel.isEmpty())
            continue;
        const QString full = dir + QLatin1Char('/') + QDir::fromNativeSeparators(rel);
        if(QFileInfo::exists(full))
        {
            g.art_path = full;
            g.art_wide = p.wide;
            break;
        }
    }
    return true;
}

/* ---- GOG (goggame-<id>.info / .ico in the game folder). Untested here. ----- */

static bool TryGog(GameInfo& g)
{
    const QString info = FindUp(
        g.exe_path, [](const QString& f) { return f.startsWith(QLatin1String("goggame-")) && f.endsWith(QLatin1String(".info")); }, 3);
    if(info.isEmpty())
        return false;
    g.store = QStringLiteral("GOG");
    const QJsonObject o = QJsonDocument::fromJson(ReadText(info).toUtf8()).object();
    const QString name = o.value(QStringLiteral("name")).toString();
    if(!name.isEmpty())
        g.name = name;
    QString ico = info;
    ico.replace(QRegularExpression(QStringLiteral("\\.info$"), QRegularExpression::CaseInsensitiveOption),
                QStringLiteral(".ico"));
    if(QFileInfo::exists(ico))
        g.icon = QIcon(ico);
    return true;
}

/* ---- Epic (launcher manifests: name only, no local art). Untested here. ---- */

static bool TryEpic(GameInfo& g)
{
    const QString pd = qEnvironmentVariable("ProgramData", QStringLiteral("C:/ProgramData"));
    const QString dir = QDir::fromNativeSeparators(pd) + QStringLiteral("/Epic/EpicGamesLauncher/Data/Manifests");
    if(!QFileInfo::exists(dir))
        return false;
    const QString exe = NormPath(g.exe_path);
    QDirIterator it(dir, {QStringLiteral("*.item")}, QDir::Files);
    while(it.hasNext())
    {
        const QJsonObject o = QJsonDocument::fromJson(ReadText(it.next()).toUtf8()).object();
        const QString loc = NormPath(o.value(QStringLiteral("InstallLocation")).toString());
        if(loc.isEmpty() || !exe.startsWith(loc + QLatin1Char('/')))
            continue;
        g.store = QStringLiteral("Epic");
        const QString name = o.value(QStringLiteral("DisplayName")).toString();
        if(!name.isEmpty())
            g.name = name;
        return true;
    }
    return false;
}

QString ExeFromSource(const QString& source)
{
    QString s = source.trimmed();
    const int colon = s.indexOf(QLatin1Char(':'));
    if(colon >= 0)
    {
        const QString prefix = s.left(colon);
        if(prefix.compare(QLatin1String("amBX"), Qt::CaseInsensitive) == 0 ||
           prefix.compare(QLatin1String("logi"), Qt::CaseInsensitive) == 0 ||
           prefix.compare(QLatin1String("lfx"), Qt::CaseInsensitive) == 0 ||
           prefix.compare(QLatin1String("cg"), Qt::CaseInsensitive) == 0 ||
           prefix.compare(QLatin1String("msi"), Qt::CaseInsensitive) == 0)
        {
            s = s.mid(colon + 1);
        }
    }
    s = s.section(QRegularExpression(QStringLiteral("[/\\\\]")), -1);
    if(s.isEmpty() || s.compare(QLatin1String("amBX"), Qt::CaseInsensitive) == 0 ||
       s.compare(QLatin1String("logi"), Qt::CaseInsensitive) == 0 ||
       s.compare(QLatin1String("lfx"), Qt::CaseInsensitive) == 0)
    {
        return {};
    }
    return s;
}

GameInfo LookupPath(const QString& full_exe_path)
{
    GameInfo g;
    g.exe_path = QDir::fromNativeSeparators(full_exe_path);
    g.name = QFileInfo(g.exe_path).completeBaseName();
    if(!TrySteam(g) && !TryGamePass(g) && !TryGog(g) && !TryEpic(g))
    {
        /* Old games: the exe's product name, unless it is an engine / OS / SDK
         * name rather than the game's ("Unreal Engine", "Microsoft® Windows®…"). */
        static const QRegularExpression generic(
            QStringLiteral("operating system|engine|launcher|microsoft|directx|\\bsdk\\b|\\(r\\)|®|™"),
            QRegularExpression::CaseInsensitiveOption);
        const QString product = VersionString(g.exe_path, L"ProductName");
        g.name = (!product.isEmpty() && !generic.match(product).hasMatch()) ? product : FolderName(g.exe_path);
    }
    if(g.icon.isNull())
        g.icon = QFileIconProvider().icon(QFileInfo(g.exe_path));
    return g;
}

const GameInfo& Lookup(const QString& exe_basename)
{
    static QHash<QString, GameInfo> cache;
    static QHash<QString, qint64> tried_ms;
    const QString key = exe_basename.toLower();
    QHash<QString, GameInfo>::iterator it = cache.find(key);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    /* Found: keep it. Not found yet: retry at most every 3 s (process scan). */
    if(it != cache.end() && (!it->exe_path.isEmpty() || now - tried_ms.value(key) < 3000))
        return *it;
    tried_ms.insert(key, now);

    const QString path = FindRunningExe(exe_basename);
    GameInfo g = path.isEmpty() ? GameInfo{} : LookupPath(path);
    if(path.isEmpty())
        g.name = QFileInfo(exe_basename).completeBaseName();
    /* Not running (yet): cache the bare name but look again next time. */
    cache.insert(key, g);
    return cache[key];
}
} // namespace GameArtLookup
