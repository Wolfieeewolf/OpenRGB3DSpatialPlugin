// SPDX-License-Identifier: GPL-2.0-or-later
// CamBXCOM replacement: proxy (log + forward Philips) or local (player → GW01).
//
// CLSID {8C779023-BD0E-43A0-A876-C4A54E0A7D5C}  IamBXCOM {2FEBF6A6-9B56-488B-8D2A-35848DD4AC92}
// Env OPENRGB_AMBX_COM=proxy|local  (default local — OpenRGB path; proxy = Philips forward)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef AMBX_PROXY_DLL
/* winmm.dll build: ambx_proxy.cpp catches the game's amBX request and calls
 * these renamed COM entry points. */
#define DllCanUnloadNow AmbxCom_DllCanUnloadNow
#define DllGetClassObject AmbxCom_DllGetClassObject
#define DllRegisterServer AmbxCom_DllRegisterServer
#define DllUnregisterServer AmbxCom_DllUnregisterServer
#endif
#include <windows.h>
#ifdef AMBX_PROXY_DLL
void AmbxProxyAttach(HMODULE mod);
#endif
#include <objbase.h>
#include <oleauto.h>

#include "../../common/gw_capture_log.h"
#include "../../common/gw_udp_emit.h"
#include "../cube/ambx_cube.h"
#include "../cube/ambx_engine.h"
#include "../player/ambx_bn.h"
#include "../player/ambx_hh.h"
#include "../player/ambx_jpak.h"
#include "../player/ambx_player.h"
#include "../player/ambx_xor.h"

#include <share.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace
{

/* {8C779023-BD0E-43A0-A876-C4A54E0A7D5C} */
static const CLSID CLSID_CamBXCOM = {
    0x8C779023, 0xBD0E, 0x43A0, {0xA8, 0x76, 0xC4, 0xA5, 0x4E, 0x0A, 0x7D, 0x5C}};
/* {2FEBF6A6-9B56-488B-8D2A-35848DD4AC92} */
static const IID IID_IamBXCOM = {
    0x2FEBF6A6, 0x9B56, 0x488B, {0x8D, 0x2A, 0x35, 0x84, 0x8D, 0xD4, 0xAC, 0x92}};

constexpr std::uint32_t kStatusOk = 0x3E8;
constexpr std::uint32_t kActualVersion = 0x0101020A;
constexpr std::uint32_t kVersionRequest = 0x01010100;

enum class Mode
{
    Proxy,
    Local
};

static Mode g_mode = Mode::Local;
static HMODULE g_module = nullptr;
static std::atomic<long> g_locks{0};
static HMODULE g_philips = nullptr;
using FnDllGetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
static FnDllGetClassObject g_philips_gco = nullptr;

static AmbxEngine::Session g_session;

/* amOEBA N/S/E/W = goal-colour wall (not room rotate). Stock Flash bakes
 * goallocation into startupscript once; redoGoalLocation() re-sends the stale
 * copy. All four locations are 7 chars — we rewrite in place and track the
 * live choice via LL mouse hook (fires before Flash) + file/env. */
static char g_amoeba_goal[8] = "ne e se"; /* default East */
static std::mutex g_goal_mu;
static std::atomic<bool> g_goal_user{false};
static HHOOK g_mouse_hook = nullptr;
static std::thread g_mouse_thread;
static std::atomic<bool> g_mouse_stop{false};
static std::atomic<DWORD> g_mouse_tid{0};

static const char* HostExeBase()
{
    static char s_base[MAX_PATH]{};
    static bool s_once = false;
    if(!s_once)
    {
        s_once = true;
        char mod[MAX_PATH]{};
        if(GetModuleFileNameA(nullptr, mod, MAX_PATH) != 0)
        {
            const char* base = mod;
            for(const char* p = mod; *p; ++p)
            {
                if(*p == '\\' || *p == '/')
                    base = p + 1;
            }
            std::snprintf(s_base, sizeof(s_base), "%s", base);
        }
    }
    return s_base;
}

static bool HostIsBiahh()
{
    return _stricmp(HostExeBase(), "biahh.exe") == 0;
}

/** ToCA Race Driver 3 (Steam 11500) — CamBXCOM + gamedata\\ambience\\ambience.jpk. */
static bool HostIsRd3()
{
    return _stricmp(HostExeBase(), "RD3.exe") == 0;
}

static bool HostIsAmoeba()
{
    return _stricmp(HostExeBase(), "amOEBA.exe") == 0;
}

/** Capture log sanitizes spaces → underscores; real exe is "amBX Defender.exe". */
static bool HostIsDefender()
{
    const char* b = HostExeBase();
    return _stricmp(b, "amBX Defender.exe") == 0 || _stricmp(b, "amBX_Defender.exe") == 0;
}

/** Zinc/Flash demos only — never JMP-hook inside UE3 BiA or RD3. */
static bool AllowExtHooks()
{
    return !HostIsBiahh() && !HostIsRd3();
}

static void Log(const char* api, const char* detail)
{
    /* Lazy session — never open files / take locks from DllMain. */
    GwCapture::BeginSession();
    GwCapture::LogApi(api, detail ? detail : "");
}

static Mode ReadMode()
{
    char buf[32]{};
    const DWORD n = GetEnvironmentVariableA("OPENRGB_AMBX_COM", buf, sizeof(buf));
    Mode env_mode = Mode::Local;
    if(n > 0 && n < sizeof(buf))
    {
        for(char* p = buf; *p; ++p)
            *p = (char)std::tolower((unsigned char)*p);
        if(std::strcmp(buf, "proxy") == 0)
            env_mode = Mode::Proxy;
    }
    /* BiA HH: stock Philips often fails ConnectEngine (status 2002 / null eng)
     * after amBX service churn → GPF in biahh.exe. Local fake Core always
     * returns non-null App/Engine tables (what worked in long play sessions).
     * Never enable fspext JMP hooks in biahh (see AllowExtHooks). Opt into
     * Philips proxy with OPENRGB_AMBX_HH_PROXY=1 once Engine is healthy. */
    if(HostIsBiahh())
    {
        char force[8]{};
        if(GetEnvironmentVariableA("OPENRGB_AMBX_HH_PROXY", force, sizeof(force)) > 0
           && force[0] != '0')
            return Mode::Proxy;
        return Mode::Local;
    }
    /* amOEBA: local player owns FunctionTwo markup; Philips Core not required. */
    if(HostIsAmoeba())
        return Mode::Local;
    /* Defender: local works since Core[1] returns a version string (stock
     * Philips needs its stopped Engine/Service, and Defender crashes in its
     * 0.mdd when Philips Core can't connect). Opt into Philips proxy with
     * OPENRGB_AMBX_DEFENDER_PROXY=1. */
    if(HostIsDefender())
    {
        char force[8]{};
        if(GetEnvironmentVariableA("OPENRGB_AMBX_DEFENDER_PROXY", force, sizeof(force)) > 0
           && force[0] != '0')
            return Mode::Proxy;
        return Mode::Local;
    }
    return env_mode;
}

static std::wstring PhilipsDllPath()
{
    wchar_t local[MAX_PATH]{};
    if(GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0)
        return {};
    std::wstring path = local;
    path += L"\\OpenRGB\\ambx\\amBX_InterfacesCOM.philips.dll";
    return path;
}

static bool EnsurePhilipsLoaded()
{
    if(g_philips && g_philips_gco)
        return true;
    const std::wstring path = PhilipsDllPath();
    if(path.empty())
    {
        Log("ambx_com", "LOCALAPPDATA missing");
        return false;
    }
    g_philips = LoadLibraryW(path.c_str());
    if(!g_philips)
    {
        char detail[512];
        std::snprintf(detail, sizeof(detail), "LoadLibrary philips failed err=%lu", GetLastError());
        Log("ambx_com", detail);
        return false;
    }
    g_philips_gco = (FnDllGetClassObject)GetProcAddress(g_philips, "DllGetClassObject");
    if(!g_philips_gco)
    {
        Log("ambx_com", "DllGetClassObject missing on philips DLL");
        return false;
    }
    Log("ambx_com", "philips DLL loaded");
    return true;
}

static void EnsureRenderThread()
{
    /* Fades run at the game's own times, as Philips' engine runs them.
     * OPENRGB_AMBX_FAST=1 cuts fades under 0.5 s to 0.06 s (snappier, not 1:1). */
    static std::once_flag s_fast;
    std::call_once(s_fast, [] {
        char env[8]{};
        const bool on = GetEnvironmentVariableA("OPENRGB_AMBX_FAST", env, sizeof(env)) > 0
                        && (env[0] == '1' || env[0] == 'y' || env[0] == 'Y');
        if(on)
            AmbxPlayer::SetQuickFades(0.5, 0.06);
        Log("player.quick_fades", on ? "below=0.5 cap=0.06" : "off");
    });
    g_session.Start();
}

static void StopRenderThread()
{
    g_session.Stop();
}

static bool TryHookFspextFunctionTwo();
static void EnsureExtHookPoller();
static void StopExtHookPoller();
static void SelfTestDefenderMarkup();
static void StopAmoebaGoalMouseHook();
static std::atomic<bool> g_probe_done{false};
static bool InstallJmpHook(void* target, void* detour, void* trampoline, unsigned steal);
static void TryHookBinkOpen();
static void TryHookHostCreateFile();
static void TryHookHostTrace();
static void TryRd3BinkName(const char* path);
static void TryHhAmbxPath(const char* path);
static void HhScheduleInGameBackground();
static void HhPlayNamedFile(const std::string& key_raw, const char* subdir, const char* log_ok,
                            const char* log_miss, int rate_ms);
static void TrySubmitMarkup(const void* p, std::size_t hint_size);

/* Engine connection of the Send being handled (-1 = none), so the session can
 * drop what that connection set up when it is released. */
static thread_local int t_send_conn = -1;

/** If p looks like a path to a .ambx / .amBX_bn file, read + submit (HH movie/event). */
static void TrySubmitAmbxPath(const void* p)
{
    if(!p || IsBadReadPtr(p, 8))
        return;
    std::string file;
    const auto* c = (const char*)p;
    const auto* w = (const wchar_t*)p;
    if(!IsBadReadPtr(c, 4) && (unsigned char)c[0] >= 0x20 && (unsigned char)c[0] < 0x7f && c[1] != 0)
    {
        const std::size_t n = strnlen(c, MAX_PATH - 1);
        if(n < 6 || IsBadReadPtr(c, n + 1))
            return;
        file.assign(c, n);
    }
    else if(!IsBadReadPtr(w, sizeof(wchar_t) * 2) && w[0] >= 0x20 && w[0] < 0x7f && w[1] != 0)
    {
        const std::size_t n = wcsnlen(w, MAX_PATH - 1);
        if(n < 6 || IsBadReadPtr(w, (n + 1) * sizeof(wchar_t)))
            return;
        char mb[MAX_PATH]{};
        if(WideCharToMultiByte(CP_ACP, 0, w, (int)n, mb, MAX_PATH - 1, nullptr, nullptr) <= 0)
            return;
        file = mb;
    }
    else
    {
        return;
    }
    std::string lower = file;
    for(char& q : lower)
        q = (char)std::tolower((unsigned char)q);
    const bool ok_ext = lower.size() >= 5
                        && (lower.compare(lower.size() - 5, 5, ".ambx") == 0
                            || (lower.size() >= 8 && lower.compare(lower.size() - 8, 8, ".ambx_bn") == 0));
    if(!ok_ext)
        return;
    FILE* f = nullptr;
    if(fopen_s(&f, file.c_str(), "rb") != 0 || !f)
    {
        Log("EngineClient.path_miss", file.c_str());
        return;
    }
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if(sz < 8 || sz > 8 * 1024 * 1024)
    {
        std::fclose(f);
        return;
    }
    std::string raw((std::size_t)sz, '\0');
    if(std::fread(raw.data(), 1, (std::size_t)sz, f) != (std::size_t)sz)
    {
        std::fclose(f);
        return;
    }
    std::fclose(f);
    Log("EngineClient.path", file.c_str());
    TrySubmitMarkup(raw.data(), raw.size());
}

/** Brothers in Arms HH: Ambience\Events + Cinematics catalogs + Preload bootstrap.
 * Native surface (biahh.exe UAmBXManager): InitAmBX, PlayEvent/PlayMovie,
 * FireWeapon, SetOverall*, NotifyScene*, etc. → CamBXCOM after CoCreate. */
static std::mutex g_hh_mu;
static std::unordered_set<std::string> g_hh_events;
static std::unordered_set<std::string> g_hh_cinematics; /* basename lower, no ext */
static std::string g_hh_ambience;
static std::atomic<bool> g_hh_bootstrapped{false};
/** Exclusive forever cinematics stick until Clear — same class of bug as RD3 menu.ambx. */
static std::atomic<bool> g_hh_cinematic_sticky{false};
/** Set on the first EngineClient Send: the game drives amBX itself from then on. */
static std::atomic<bool> g_engine_live{false};

static std::string HhLower(std::string s)
{
    for(char& c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

static bool HhResolveAmbienceDir(std::string& out)
{
    out.clear();
    wchar_t host[MAX_PATH]{};
    if(!GetModuleFileNameW(nullptr, host, MAX_PATH))
        return false;
    std::wstring w = host;
    const std::size_t slash = w.find_last_of(L"\\/");
    if(slash == std::wstring::npos)
        return false;
    w.resize(slash);
    const std::size_t slash2 = w.find_last_of(L"\\/");
    if(slash2 == std::wstring::npos)
        return false;
    w.resize(slash2);
    w += L"\\SumacGame\\Ambience";
    if(GetFileAttributesW(w.c_str()) == INVALID_FILE_ATTRIBUTES)
        return false;
    char mb[MAX_PATH]{};
    if(WideCharToMultiByte(CP_ACP, 0, w.c_str(), -1, mb, MAX_PATH, nullptr, nullptr) <= 0)
        return false;
    out = mb;
    return true;
}

static void HhLoadEventsCatalogLocked()
{
    g_hh_events.clear();
    if(g_hh_ambience.empty())
        return;
    std::ifstream in(g_hh_ambience + "\\Events.ini");
    if(!in)
    {
        Log("hh.events", "Events.ini missing");
        return;
    }
    std::string line;
    while(std::getline(in, line))
    {
        while(!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        if(line.empty() || line[0] == ';' || line[0] == '#')
            continue;
        g_hh_events.insert(HhLower(line));
    }
    char d[64];
    std::snprintf(d, sizeof(d), "catalog=%u", (unsigned)g_hh_events.size());
    Log("hh.events", d);
}

static void HhLoadCinematicsCatalogLocked()
{
    g_hh_cinematics.clear();
    if(g_hh_ambience.empty())
        return;
    const std::string dir = g_hh_ambience + "\\Cinematics\\*";
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA(dir.c_str(), &fd);
    if(h == INVALID_HANDLE_VALUE)
    {
        Log("hh.cinematics", "dir missing");
        return;
    }
    do
    {
        if(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        std::string name = fd.cFileName;
        const std::size_t dot = name.find_last_of('.');
        if(dot == std::string::npos)
            continue;
        std::string ext = HhLower(name.substr(dot));
        if(ext != ".ambx")
            continue;
        g_hh_cinematics.insert(HhLower(name.substr(0, dot)));
    } while(FindNextFileA(h, &fd));
    FindClose(h);
    char d[64];
    std::snprintf(d, sizeof(d), "catalog=%u", (unsigned)g_hh_cinematics.size());
    Log("hh.cinematics", d);
}

static bool HhReadFile(const std::string& path, std::string& raw)
{
    raw.clear();
    FILE* f = nullptr;
    if(fopen_s(&f, path.c_str(), "rb") != 0 || !f)
        return false;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if(sz < 8 || sz > 8 * 1024 * 1024)
    {
        std::fclose(f);
        return false;
    }
    raw.assign((std::size_t)sz, '\0');
    const bool ok = std::fread(raw.data(), 1, (std::size_t)sz, f) == (std::size_t)sz;
    std::fclose(f);
    return ok;
}

/** Pull a short ASCII event/movie name from char*, wchar*, or UE3 FString*. */
static bool HhExtractName(const void* p, std::string& out, std::size_t min_len, std::size_t max_len)
{
    out.clear();
    if(!p || IsBadReadPtr(p, 4))
        return false;
    auto accept = [&](const char* s, std::size_t n) -> bool {
        if(n < min_len || n > max_len || IsBadReadPtr(s, n + 1))
            return false;
        for(std::size_t i = 0; i < n; ++i)
        {
            const unsigned char c = (unsigned char)s[i];
            if(c < 0x20 || c >= 0x7f)
                return false;
            if(s[i] == '\\' || s[i] == '/' || s[i] == ':' || s[i] == '<' || s[i] == '>')
                return false;
        }
        out.assign(s, n);
        return true;
    };

    const auto* c = (const char*)p;
    if((unsigned char)c[0] >= 0x20 && (unsigned char)c[0] < 0x7f && c[1] != 0)
    {
        const std::size_t n = strnlen(c, 96);
        if(accept(c, n))
            return true;
    }

    const auto* w = (const wchar_t*)p;
    if(!IsBadReadPtr(w, sizeof(wchar_t) * 2) && w[0] >= 0x20 && w[0] < 0x7f && w[1] != 0)
    {
        const std::size_t n = wcsnlen(w, 96);
        if(n >= min_len && n <= max_len && !IsBadReadPtr(w, (n + 1) * sizeof(wchar_t)))
        {
            char mb[96]{};
            if(WideCharToMultiByte(CP_ACP, 0, w, (int)n, mb, (int)sizeof(mb) - 1, nullptr, nullptr) > 0
               && accept(mb, std::strlen(mb)))
                return true;
        }
    }

    /* UE3 FString: { TCHAR* Data; INT ArrayNum; INT ArrayMax; } */
    if(!IsBadReadPtr(p, 12))
    {
        const auto* fs = (const std::uint32_t*)p;
        const auto data = (const wchar_t*)(std::uintptr_t)fs[0];
        const int num = (int)fs[1];
        if(data && num >= (int)min_len && num <= (int)max_len + 1
           && !IsBadReadPtr(data, (std::size_t)num * sizeof(wchar_t)))
        {
            /* ArrayNum often includes trailing NUL. */
            int n = num;
            if(n > 0 && data[n - 1] == 0)
                --n;
            if(n >= (int)min_len && n <= (int)max_len)
            {
                char mb[96]{};
                if(WideCharToMultiByte(CP_ACP, 0, data, n, mb, (int)sizeof(mb) - 1, nullptr, nullptr) > 0
                   && accept(mb, std::strlen(mb)))
                    return true;
            }
        }
    }
    return false;
}

/** After loading.ambx, drop sticky wash and play InGameBackground (Events catalog). */
static void HhScheduleInGameBackground()
{
    static std::atomic<bool> s_armed{false};
    if(s_armed.exchange(true))
        return;
    try
    {
        std::thread([] {
            std::this_thread::sleep_for(std::chrono::seconds(3));
            if(!HostIsBiahh() || g_hh_ambience.empty())
            {
                s_armed.store(false);
                return;
            }
            /* With a live engine HH plays and retracts its own menu overlay;
             * replaying menusbg here stuck it on through gameplay. */
            if(g_engine_live.load())
            {
                Log("hh.ingame", "skip menusbg (engine live)");
                s_armed.store(false);
                return;
            }
            /* No InGameBackground.ambx — menusbg is the in-mission wash in Events\. */
            Log("hh.ingame", "menusbg (post-loading)");
            HhPlayNamedFile("menusbg", "Events", "hh.play", "hh.play_miss", 500);
            /* Allow another arm next loading screen. */
            s_armed.store(false);
        }).detach();
    }
    catch(...)
    {
        s_armed.store(false);
        Log("hh.ingame", "schedule failed");
    }
}

/** With a live engine HH sends its own events, loading and cutscene markup; the
 *  side channel only adds the boot logos it never sends (they end on their own:
 *  8.4 s / 6.7 s). Returns true to play. */
static bool HhLiveSideChannel(const std::string& key, const char* subdir)
{
    const bool is_cine = subdir[0] == 'C' || subdir[0] == 'c';
    if(is_cine && (key == "ubisoft_logo" || key == "gearbox_logo" || key == "ambx_logo"))
        return true;
    Log("hh.side_skip", key.c_str());
    return false;
}

/** The side channel (HH's own .ambx files played from file opens / name hooks)
 *  dates from before our engine reached the game. On Philips' route HH sends
 *  everything itself, boot logos included, so it is off unless
 *  OPENRGB_AMBX_HH_SIDE=1. */
static bool HhSideChannelOn()
{
    static const bool on = [] {
        char env[8]{};
        return GetEnvironmentVariableA("OPENRGB_AMBX_HH_SIDE", env, sizeof(env)) > 0
               && (env[0] == '1' || env[0] == 'y' || env[0] == 'Y');
    }();
    return on;
}

static void HhPlayNamedFile(const std::string& key_raw, const char* subdir, const char* log_ok,
                            const char* log_miss, int rate_ms)
{
    if(g_hh_ambience.empty() || key_raw.empty())
        return;
    if(!HhSideChannelOn())
    {
        Log("hh.side_off", key_raw.c_str());
        return;
    }
    const std::string key = HhLower(key_raw);
    if(g_engine_live.load() && !HhLiveSideChannel(key, subdir))
        return;
    static std::mutex s_rate_mu;
    static std::string s_last_key;
    static std::chrono::steady_clock::time_point s_last_tp{};
    {
        std::lock_guard<std::mutex> lock(s_rate_mu);
        const auto now = std::chrono::steady_clock::now();
        if(key == s_last_key && now - s_last_tp < std::chrono::milliseconds(rate_ms))
            return;
        /* Cinematics skip the global gap: the boot burst of event opens used to
         * eat the Ubisoft logo ~30 ms later. */
        const bool cine = subdir[0] == 'C' || subdir[0] == 'c';
        if(!cine && now - s_last_tp < std::chrono::milliseconds(150))
            return;
        s_last_key = key;
        s_last_tp = now;
    }
    const char* exts[] = {".ambx", ".amBX", ".AMBX"};
    std::string raw;
    std::string used;
    for(const char* ext : exts)
    {
        std::string path = g_hh_ambience + "\\" + subdir + "\\" + key_raw + ext;
        if(HhReadFile(path, raw))
        {
            used = std::move(path);
            break;
        }
        path = g_hh_ambience + "\\" + subdir + "\\" + key + ext;
        if(HhReadFile(path, raw))
        {
            used = std::move(path);
            break;
        }
    }
    if(used.empty())
    {
        Log(log_miss, key.c_str());
        return;
    }
    Log(log_ok, used.c_str());
    EnsureRenderThread();
    /* Cinematics (and leaving one for Events) must Clear sticky exclusive packs or
     * boot logos / FoS_Intro wash through menus and later cutscenes. */
    const bool is_cine = (subdir[0] == 'C' || subdir[0] == 'c');
    if(g_engine_live.load())
    {
        /* Live engine: never Clear — it wiped HH's own RT_E lights and the
         * realtime colour stream went black. */
        TrySubmitMarkup(raw.data(), raw.size());
        return;
    }
    if(is_cine || g_hh_cinematic_sticky.load())
    {
        g_session.Clear();
        g_hh_cinematic_sticky.store(false);
        Log("hh.clear", is_cine ? key.c_str() : "leave_cine");
    }
    TrySubmitMarkup(raw.data(), raw.size());
    if(is_cine)
    {
        g_hh_cinematic_sticky.store(true);
        /* Boot logos keep their look; everything else (loading / FoS_Intro / midtro)
         * is exclusive forever — schedule menusbg so we don't stick on wash when
         * native PlayEvent never opens Events\*.ambx. */
        if(key != "ubisoft_logo" && key != "gearbox_logo" && key != "ambx_logo")
            HhScheduleInGameBackground();
    }
}

static void TryPlayHhEventName(const void* p)
{
    /* On by default for BiAHH (catalog + len>=6 + rate limit). Opt out:
     * OPENRGB_AMBX_HH_PLAY=0. Was off because short names strobed GW01. */
    static int s_play_env = -1;
    if(s_play_env < 0)
    {
        char env[8]{};
        if(GetEnvironmentVariableA("OPENRGB_AMBX_HH_PLAY", env, sizeof(env)) > 0
           && (env[0] == '0' || env[0] == 'n' || env[0] == 'N'))
            s_play_env = 0;
        else
            s_play_env = 1;
    }
    if(!s_play_env || !HostIsBiahh())
        return;
    if(g_hh_ambience.empty())
        return;
    std::string name;
    /* Require length >= 6 so hit/bump/scope/vault never match noise. */
    if(!HhExtractName(p, name, 6, 80))
        return;
    const std::string key = HhLower(name);
    {
        std::lock_guard<std::mutex> lock(g_hh_mu);
        if(g_hh_events.find(key) == g_hh_events.end())
            return;
    }
    HhPlayNamedFile(name, "Events", "hh.play", "hh.play_miss", 1500);
}

/** PlayMovie / PreloadMovie — Cinematics\<name>.ambx (always on for biahh). */
static void TryPlayHhMovieName(const void* p)
{
    if(!HostIsBiahh())
        return;
    if(g_hh_ambience.empty())
        return;
    std::string name;
    /* Movie names are longer (HH_Intro, Gearbox_logo); avoid 1–3 char noise. */
    if(!HhExtractName(p, name, 4, 80))
        return;
    const std::string key = HhLower(name);
    {
        std::lock_guard<std::mutex> lock(g_hh_mu);
        if(g_hh_cinematics.find(key) == g_hh_cinematics.end())
            return;
    }
    HhPlayNamedFile(name, "Cinematics", "hh.movie", "hh.movie_miss", 2500);
}

/** CreateFile path → Events/Cinematics basename (UE3 may open the .ambx itself).
 *  Accepts \\ or /, folder marks, or bare basename.ambx when catalog knows it. */
static void TryHhAmbxPath(const char* path)
{
    if(!HostIsBiahh() || !path || g_hh_ambience.empty())
        return;
    const std::size_t n = strnlen(path, MAX_PATH);
    if(n < 6 || n >= MAX_PATH)
        return;
    std::string low = HhLower(std::string(path, n));
    for(char& c : low)
        if(c == '/')
            c = '\\';

    std::string base = low;
    const std::size_t slash = base.find_last_of('\\');
    if(slash != std::string::npos)
        base = base.substr(slash + 1);
    const std::size_t dot = base.find_last_of('.');
    if(dot == std::string::npos)
        return;
    const std::string ext = base.substr(dot);
    /* Game may open .retr/.time beside the script — treat as play of the .ambx. */
    if(ext != ".ambx" && ext != ".retr" && ext != ".time")
        return;
    base.resize(dot);
    if(base.size() < 3)
        return;

    const bool in_events = low.find("\\events\\") != std::string::npos;
    const bool in_cine = low.find("\\cinematics\\") != std::string::npos;
    bool as_event = in_events;
    bool as_cine = in_cine;
    if(!as_event && !as_cine)
    {
        std::lock_guard<std::mutex> lock(g_hh_mu);
        as_cine = g_hh_cinematics.find(base) != g_hh_cinematics.end();
        as_event = !as_cine && g_hh_events.find(base) != g_hh_events.end();
    }
    if(!as_event && !as_cine)
    {
        /* Still interesting — midtro/combat opens we failed to classify. */
        if(low.find("ambience") != std::string::npos || low.find(".ambx") != std::string::npos)
            Log("hh.cf_probe", path);
        return;
    }
    if(as_event && base.size() < 4 && !in_events)
        return; /* bare short names are too noisy unless under Events\ */
    {
        std::lock_guard<std::mutex> lock(g_hh_mu);
        if(as_event && g_hh_events.find(base) == g_hh_events.end())
            return;
        if(as_cine && g_hh_cinematics.find(base) == g_hh_cinematics.end())
            return;
    }
    if(as_cine)
        HhPlayNamedFile(base, "Cinematics", "hh.movie", "hh.movie_miss", 2500);
    else if(g_engine_live.load())
    {
        /* With a live engine HH reads every event file once at boot (trace:
         * 327 opens, none in play) — an open is a preload, not a play. */
        Log("hh.open_preload", base.c_str());
    }
    else
        HhPlayNamedFile(base, "Events", "hh.play", "hh.play_miss", 1500);
}

static void TryHhBootstrap(const char* app_name)
{
    if(!HostIsBiahh())
        return;
    if(g_hh_bootstrapped.exchange(true))
        return;
    std::string ambience;
    if(!HhResolveAmbienceDir(ambience))
    {
        Log("hh.bootstrap", "Ambience dir not found");
        g_hh_bootstrapped = false;
        return;
    }
    unsigned n_events = 0;
    unsigned n_cine = 0;
    {
        std::lock_guard<std::mutex> lock(g_hh_mu);
        g_hh_ambience = ambience;
        HhLoadEventsCatalogLocked();
        HhLoadCinematicsCatalogLocked();
        n_events = (unsigned)g_hh_events.size();
        n_cine = (unsigned)g_hh_cinematics.size();
    }
    char d[192];
    std::snprintf(d,
                  sizeof(d),
                  "app=%s ambience=%s events=%u cinematics=%u",
                  app_name ? app_name : "-",
                  ambience.c_str(),
                  n_events,
                  n_cine);
    Log("hh.bootstrap", d);

    std::string raw;
    const std::string preload = ambience + "\\Preload\\PreloadMedia.amBX";
    if(HhReadFile(preload, raw))
    {
        Log("hh.preload", preload.c_str());
        EnsureRenderThread();
        TrySubmitMarkup(raw.data(), raw.size());
    }
    else
        Log("hh.preload", "PreloadMedia.amBX missing");

    /* Catch Events/Cinematics opens + Bink logos + wide/FString PlayEvent names. */
    TryHookHostCreateFile();
    TryHookBinkOpen();
}

/** Race Driver 3 — ambience.jpk catalog (scripts.ini names → .ambx blobs). */
static std::mutex g_rd3_mu;
static std::vector<std::uint8_t> g_rd3_jpak;
static std::vector<AmbxJpak::Entry> g_rd3_entries;
static std::unordered_set<std::string> g_rd3_keys; /* basename lower, no ext */
static std::string g_rd3_jpak_path;
static std::atomic<bool> g_rd3_bootstrapped{false};
/** menu.ambx preload is exclusive+forever — must Clear before seq/live or it washes. */
static std::atomic<bool> g_rd3_menu_sticky{false};

/* What our own menu.ambx submits added. Leaving the menu retracts only these:
 * a full Clear also wiped the game's own forever RT_E light objects (sent once at
 * start-up), so races then got colour updates with nothing to show them on. */
static std::mutex g_rd3_menu_names_mu;
static std::vector<std::string> g_rd3_menu_exps;

static void Rd3SubmitMenu(const std::string& markup)
{
    if(!AmbxPlayer::LooksLikeMarkup(markup.data(), markup.size()))
    {
        TrySubmitMarkup(markup.data(), markup.size()); /* scrambled: old path */
        g_rd3_menu_sticky.store(true);
        return;
    }
    const AmbxPlayer::SubmitResult r = g_session.Submit(markup.data(), markup.size());
    std::lock_guard<std::mutex> lock(g_rd3_menu_names_mu);
    for(const std::string& e : r.experiences)
        if(std::find(g_rd3_menu_exps.begin(), g_rd3_menu_exps.end(), e) == g_rd3_menu_exps.end())
            g_rd3_menu_exps.push_back(e);
    g_rd3_menu_sticky.store(true);
}

static void Rd3DropStickyMenu(const char* why)
{
    if(!g_rd3_menu_sticky.exchange(false))
        return;
    std::vector<std::string> exps;
    {
        std::lock_guard<std::mutex> lock(g_rd3_menu_names_mu);
        exps.swap(g_rd3_menu_exps);
    }
    g_session.Retract(exps, {});
    std::string d = why ? why : "-";
    d += " retract:";
    for(const std::string& e : exps)
        d += " " + e;
    Log("rd3.clear_menu", d.c_str());
}

static bool Rd3ResolveJpakPath(std::string& out)
{
    out.clear();
    wchar_t host[MAX_PATH]{};
    if(!GetModuleFileNameW(nullptr, host, MAX_PATH))
        return false;
    std::wstring w = host;
    const std::size_t slash = w.find_last_of(L"\\/");
    if(slash == std::wstring::npos)
        return false;
    w.resize(slash);
    w += L"\\gamedata\\ambience\\ambience.jpk";
    if(GetFileAttributesW(w.c_str()) == INVALID_FILE_ATTRIBUTES)
        return false;
    char mb[MAX_PATH]{};
    if(WideCharToMultiByte(CP_ACP, 0, w.c_str(), -1, mb, MAX_PATH, nullptr, nullptr) <= 0)
        return false;
    out = mb;
    return true;
}

static void TryPlayRd3ScriptName(const void* p, bool as_movie = false)
{
    if(!HostIsRd3())
        return;
    std::vector<std::uint8_t> file;
    std::vector<AmbxJpak::Entry> entries;
    {
        std::lock_guard<std::mutex> lock(g_rd3_mu);
        if(g_rd3_entries.empty())
            return;
        file = g_rd3_jpak;
        entries = g_rd3_entries;
    }
    if(!p || IsBadReadPtr(p, 4))
        return;

    auto try_key = [&](const std::string& key_raw) {
        if(key_raw.size() < 2 || key_raw.size() > 64)
            return;
        for(char c : key_raw)
        {
            if(c == '\\' || c == '/' || c == ':' || c == '<' || c == '>')
                return;
        }
        const std::string key = AmbxJpak::Lower(key_raw);
        std::string base = key;
        const std::size_t dot = base.find_last_of('.');
        if(dot != std::string::npos)
            base = base.substr(0, dot);
        {
            std::lock_guard<std::mutex> lock(g_rd3_mu);
            if(g_rd3_keys.find(base) == g_rd3_keys.end())
                return;
        }
        static std::mutex s_rate_mu;
        static std::string s_last;
        static std::chrono::steady_clock::time_point s_last_tp{};
        {
            std::lock_guard<std::mutex> lock(s_rate_mu);
            const auto now = std::chrono::steady_clock::now();
            if(key == s_last && now - s_last_tp < std::chrono::milliseconds(1500))
                return;
            s_last = key;
            s_last_tp = now;
        }
        std::string markup;
        std::string matched;
        if(!AmbxJpak::FindAmbx(entries, file, key_raw.c_str(), markup, &matched) || markup.empty())
        {
            Log("rd3.play_miss", key.c_str());
            return;
        }
        Log("rd3.play", matched.c_str());
        EnsureRenderThread();
        /* Exclusive forever menu.ambx blocks every later experience + live setCol. */
        if(base != "menu")
        {
            Rd3DropStickyMenu(matched.c_str());
            if(as_movie && AmbxPlayer::LooksLikeMarkup(markup.data(), markup.size()))
            {
                /* A video's script: own clock, kept in step by Engine slots 5/6. */
                g_session.PlayMovie(markup.data(), markup.size());
                Log("rd3.movie", matched.c_str());
            }
            else
                TrySubmitMarkup(markup.data(), markup.size());
        }
        else
            Rd3SubmitMenu(markup);
    };

    const auto* c = (const char*)p;
    const auto* w = (const wchar_t*)p;
    if((unsigned char)c[0] >= 0x20 && (unsigned char)c[0] < 0x7f && c[1] != 0)
    {
        const std::size_t n = strnlen(c, 80);
        if(n >= 2 && n <= 64 && !IsBadReadPtr(c, n + 1))
            try_key(std::string(c, n));
    }
    else if(!IsBadReadPtr(w, sizeof(wchar_t) * 2) && w[0] >= 0x20 && w[0] < 0x7f && w[1] != 0)
    {
        const std::size_t n = wcsnlen(w, 80);
        if(n >= 2 && n <= 64 && !IsBadReadPtr(w, (n + 1) * sizeof(wchar_t)))
        {
            char mb[96]{};
            if(WideCharToMultiByte(CP_ACP, 0, w, (int)n, mb, (int)sizeof(mb) - 1, nullptr, nullptr) > 0)
                try_key(mb);
        }
    }
}

static void TryRd3Bootstrap(const char* app_name)
{
    if(!HostIsRd3())
        return;
    if(g_rd3_bootstrapped.exchange(true))
        return;
    std::string path;
    if(!Rd3ResolveJpakPath(path))
    {
        Log("rd3.bootstrap", "ambience.jpk not found");
        g_rd3_bootstrapped = false;
        return;
    }
    std::vector<std::uint8_t> file;
    std::vector<AmbxJpak::Entry> entries;
    std::string err;
    if(!AmbxJpak::LoadFile(path.c_str(), file, entries, &err))
    {
        char d[160];
        std::snprintf(d, sizeof(d), "parse fail path=%s err=%s", path.c_str(), err.empty() ? "-" : err.c_str());
        Log("rd3.bootstrap", d);
        g_rd3_bootstrapped = false;
        return;
    }
    unsigned n_ambx = 0;
    {
        std::lock_guard<std::mutex> lock(g_rd3_mu);
        g_rd3_jpak = std::move(file);
        g_rd3_entries = std::move(entries);
        g_rd3_jpak_path = path;
        g_rd3_keys.clear();
        for(const auto& e : g_rd3_entries)
        {
            std::string n = AmbxJpak::Lower(e.name);
            const std::size_t dot = n.find_last_of('.');
            if(dot == std::string::npos)
                continue;
            const std::string ext = n.substr(dot);
            if(ext != ".ambx")
                continue;
            g_rd3_keys.insert(n.substr(0, dot));
            ++n_ambx;
        }
    }
    char d[192];
    std::snprintf(d,
                  sizeof(d),
                  "app=%s jpak=%s entries=%u ambx=%u",
                  app_name ? app_name : "-",
                  path.c_str(),
                  (unsigned)g_rd3_entries.size(),
                  n_ambx);
    Log("rd3.bootstrap", d);

    /* Menu ambience = safe smoke (same role as HH PreloadMedia).
     * Opt out with OPENRGB_AMBX_RD3_PRELOAD=0 — exclusive forever menu otherwise
     * sticks through races until seq/Bink/setCol clears it. */
    char preload_env[8]{};
    const DWORD penv = GetEnvironmentVariableA("OPENRGB_AMBX_RD3_PRELOAD", preload_env, sizeof(preload_env));
    const bool want_preload = !(penv > 0 && (preload_env[0] == '0'));
    if(want_preload)
    {
        std::string markup;
        std::string matched;
        if(AmbxJpak::FindAmbx(g_rd3_entries, g_rd3_jpak, "menu", markup, &matched) && !markup.empty())
        {
            Log("rd3.preload", matched.c_str());
            EnsureRenderThread();
            Rd3SubmitMenu(markup);
        }
        else
            Log("rd3.preload", "menu.ambx missing");
    }
    else
        Log("rd3.preload", "skipped (OPENRGB_AMBX_RD3_PRELOAD=0)");

    TryHookBinkOpen();
    TryHookHostCreateFile();
}

/** Strip path + .bik (+ RD3 locale suffix) → play script / HH cinematic. */
static void TryBinkName(const char* path)
{
    if(!path || IsBadReadPtr(path, 4))
        return;
    if((unsigned char)path[0] < 0x20 || (unsigned char)path[0] >= 0x7f)
        return;
    const std::size_t n = strnlen(path, MAX_PATH);
    if(n < 5 || n >= MAX_PATH || IsBadReadPtr(path, n + 1))
        return;
    const char* base = path;
    for(std::size_t i = 0; i < n; ++i)
        if(path[i] == '\\' || path[i] == '/')
            base = path + i + 1;
    std::string key = AmbxJpak::Lower(base);
    if(key.size() >= 4 && key.compare(key.size() - 4, 4, ".bik") == 0)
        key.resize(key.size() - 4);
    else if(key.size() >= 5 && key.compare(key.size() - 5, 5, ".bik\"") == 0)
        key.resize(key.size() - 5);
    else
    {
        if(HostIsRd3())
            Log("rd3.bink_skip", base);
        return;
    }
    /* Locale: intr_toca_e → intr_toca (RD3 only) */
    if(HostIsRd3() && key.size() >= 3)
    {
        const char c = key.back();
        if(key[key.size() - 2] == '_' && (c == 'e' || c == 'f' || c == 'g' || c == 'i' || c == 's'))
            key.resize(key.size() - 2);
    }
    if(key.size() < 2)
        return;
    if(HostIsRd3())
    {
        Log("rd3.bink", key.c_str());
        g_session.StopMovie(); /* a new video: the last one's movie is over */
        TryPlayRd3ScriptName(key.c_str(), true);
    }
    if(HostIsBiahh())
    {
        bool known = false;
        {
            std::lock_guard<std::mutex> lock(g_hh_mu);
            known = g_hh_cinematics.find(key) != g_hh_cinematics.end();
        }
        if(known)
        {
            /* Movies\Gearbox_logo.bik → Cinematics\gearbox_logo.ambx */
            Log("hh.bink", key.c_str());
            HhPlayNamedFile(key, "Cinematics", "hh.movie", "hh.movie_miss", 2500);
        }
        else
            Log("hh.bink_skip", key.c_str());
    }
}

static void TryBinkNameW(const wchar_t* path)
{
    if(!path || IsBadReadPtr(path, sizeof(wchar_t) * 4))
        return;
    char mb[MAX_PATH]{};
    if(WideCharToMultiByte(CP_ACP, 0, path, -1, mb, MAX_PATH, nullptr, nullptr) <= 0)
        return;
    TryBinkName(mb);
}

static void TryRd3BinkName(const char* path)
{
    TryBinkName(path);
}

static void TryRd3BinkNameW(const wchar_t* path)
{
    TryBinkNameW(path);
}

using FnBinkOpen = void*(__stdcall*)(const char* name, unsigned flags);
static FnBinkOpen g_bink_open_tramp = nullptr;
static unsigned char g_bink_tramp_bytes[32]{};
static std::atomic<bool> g_bink_hooked{false};

using FnCreateFileW = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using FnCreateFileA = HANDLE(WINAPI*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using FnReadFile = BOOL(WINAPI*)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
static FnReadFile g_read_file = nullptr;

/* Trace (HH, OPENRGB_GW_CAPTURE=full): every distinct path opened, and reads
 * on handles under Ambience\. Diagnostic for "who plays combat events". */
static std::mutex g_trace_mu;
static std::unordered_set<std::string> g_trace_paths;
static std::vector<std::pair<HANDLE, std::string>> g_trace_handles;

static void TraceOpen(const char* path, HANDLE h)
{
    if(!path || !HostIsBiahh())
        return;
    std::string low = AmbxJpak::Lower(path);
    const bool amb = low.find("ambience") != std::string::npos || low.find(".ambx") != std::string::npos
                     || low.find(".retr") != std::string::npos;
    std::lock_guard<std::mutex> lk(g_trace_mu);
    if(amb && h != INVALID_HANDLE_VALUE)
    {
        g_trace_handles.erase(std::remove_if(g_trace_handles.begin(), g_trace_handles.end(),
                                             [&](const auto& e) { return e.first == h; }),
                              g_trace_handles.end());
        g_trace_handles.emplace_back(h, path);
        if(g_trace_handles.size() > 256)
            g_trace_handles.erase(g_trace_handles.begin());
    }
    if(amb || (g_trace_paths.size() < 3000 && g_trace_paths.insert(low).second))
    {
        char d[MAX_PATH + 32];
        std::snprintf(d, sizeof(d), "%s%s", h == INVALID_HANDLE_VALUE ? "FAIL " : "", path);
        Log(amb ? "trace.open_ambx" : "trace.open", d);
    }
}

static BOOL WINAPI Hook_ReadFile(HANDLE h, LPVOID buf, DWORD want, LPDWORD got, LPOVERLAPPED ov)
{
    const BOOL ok = g_read_file ? g_read_file(h, buf, want, got, ov) : FALSE;
    std::string path;
    {
        std::lock_guard<std::mutex> lk(g_trace_mu);
        for(const auto& e : g_trace_handles)
            if(e.first == h)
                path = e.second;
    }
    if(!path.empty())
    {
        char d[MAX_PATH + 64];
        std::snprintf(d, sizeof(d), "want=%lu got=%lu ok=%d %s", (unsigned long)want,
                      (unsigned long)(got ? *got : 0), ok ? 1 : 0, path.c_str());
        Log("trace.read_ambx", d);
    }
    return ok;
}
static FnCreateFileW g_create_file_w = nullptr;
static FnCreateFileA g_create_file_a = nullptr;
static std::atomic<bool> g_create_file_hooked{false};
static std::atomic<bool> g_create_file_a_hooked{false};

static void* __stdcall Hook_BinkOpen(const char* name, unsigned flags)
{
    /* BINKFILEHANDLE: the first argument is an open Win32 file handle, not a
     * path (RD3 opens its movies this way). Reading it as a string crashed RD3. */
    constexpr unsigned kBinkFileHandle = 0x00800000u;
    const char* tag = HostIsBiahh() ? "hh.bink_enter" : "rd3.bink_enter";
    char path[MAX_PATH]{};
    const char* movie = nullptr;
    if(flags & kBinkFileHandle)
    {
        const DWORD n = GetFinalPathNameByHandleA((HANDLE)name, path, MAX_PATH, FILE_NAME_NORMALIZED);
        if(n > 0 && n < MAX_PATH)
            movie = path;
    }
    else if((std::uintptr_t)name > 0xFFFFu && !IsBadReadPtr(name, 1))
    {
        const std::size_t len = strnlen(name, MAX_PATH);
        if(len < MAX_PATH && !IsBadReadPtr(name, len + 1))
            movie = name;
    }
    char d[MAX_PATH + 48];
    std::snprintf(d, sizeof(d), "%s flags=%08X", movie ? movie : "(no name)", flags);
    Log(tag, d);
    if(movie)
        TryBinkName(movie);
    return g_bink_open_tramp ? g_bink_open_tramp(name, flags) : nullptr;
}

/** Patch one IAT thunk in `host` that imports `func` from a module whose name
 *  contains `dll_substr` (case-insensitive). Returns previous pointer. */
static void* PatchHostIat(HMODULE host, const char* dll_substr, const char* func, void* detour)
{
    if(!host || !dll_substr || !func || !detour)
        return nullptr;
    auto* dos = (IMAGE_DOS_HEADER*)host;
    if(dos->e_magic != IMAGE_DOS_SIGNATURE)
        return nullptr;
    auto* nt = (IMAGE_NT_HEADERS*)((std::uint8_t*)host + dos->e_lfanew);
    if(nt->Signature != IMAGE_NT_SIGNATURE)
        return nullptr;
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if(!dir.VirtualAddress || !dir.Size)
        return nullptr;
    auto* imp = (IMAGE_IMPORT_DESCRIPTOR*)((std::uint8_t*)host + dir.VirtualAddress);
    for(; imp->Name; ++imp)
    {
        const char* mod = (const char*)((std::uint8_t*)host + imp->Name);
        if(!mod)
            continue;
        const std::string mod_l = AmbxJpak::Lower(mod);
        const std::string want = AmbxJpak::Lower(dll_substr);
        if(mod_l.find(want) == std::string::npos)
            continue;
        auto* thunk = (IMAGE_THUNK_DATA*)((std::uint8_t*)host + imp->FirstThunk);
        auto* orig = imp->OriginalFirstThunk
                         ? (IMAGE_THUNK_DATA*)((std::uint8_t*)host + imp->OriginalFirstThunk)
                         : thunk;
        for(; orig->u1.AddressOfData; ++orig, ++thunk)
        {
            if(IMAGE_SNAP_BY_ORDINAL(orig->u1.Ordinal))
                continue;
            auto* ibn = (IMAGE_IMPORT_BY_NAME*)((std::uint8_t*)host + orig->u1.AddressOfData);
            if(!ibn || strcmp(ibn->Name, func) != 0)
                continue;
            void* prev = (void*)thunk->u1.Function;
            DWORD old = 0;
            if(!VirtualProtect(&thunk->u1.Function, sizeof(void*), PAGE_EXECUTE_READWRITE, &old))
                return nullptr;
            thunk->u1.Function = (ULONG_PTR)detour;
            VirtualProtect(&thunk->u1.Function, sizeof(void*), old, &old);
            return prev;
        }
    }
    return nullptr;
}

static HANDLE WINAPI Hook_CreateFileW(LPCWSTR name,
                                      DWORD access,
                                      DWORD share,
                                      LPSECURITY_ATTRIBUTES sa,
                                      DWORD disp,
                                      DWORD flags,
                                      HANDLE template_file)
{
    if(name)
    {
        TryBinkNameW(name);
        char mb[MAX_PATH]{};
        if(WideCharToMultiByte(CP_ACP, 0, name, -1, mb, MAX_PATH, nullptr, nullptr) > 0)
            TryHhAmbxPath(mb);
    }
    const HANDLE h = g_create_file_w ? g_create_file_w(name, access, share, sa, disp, flags, template_file)
                                     : INVALID_HANDLE_VALUE;
    if(name)
    {
        char mb[MAX_PATH]{};
        if(WideCharToMultiByte(CP_ACP, 0, name, -1, mb, MAX_PATH, nullptr, nullptr) > 0)
            TraceOpen(mb, h);
    }
    return h;
}

static HANDLE WINAPI Hook_CreateFileA(LPCSTR name,
                                      DWORD access,
                                      DWORD share,
                                      LPSECURITY_ATTRIBUTES sa,
                                      DWORD disp,
                                      DWORD flags,
                                      HANDLE template_file)
{
    if(name)
    {
        TryBinkName(name);
        TryHhAmbxPath(name);
    }
    const HANDLE h = g_create_file_a ? g_create_file_a(name, access, share, sa, disp, flags, template_file)
                                     : INVALID_HANDLE_VALUE;
    TraceOpen(name, h);
    return h;
}


/* ---- trace: registry / named objects / windows / process scans (HH) ----
 * Finds the game's "is amBX present" check, which never reaches our COM. */
static std::string TraceW(LPCWSTR w)
{
    if(!w)
        return "-";
    if(IS_INTRESOURCE(w))
        return "#int";
    char mb[512]{};
    WideCharToMultiByte(CP_ACP, 0, w, -1, mb, sizeof(mb) - 1, nullptr, nullptr);
    return mb;
}
static std::string TraceA(LPCSTR a)
{
    if(!a)
        return "-";
    if(IS_INTRESOURCE(a))
        return "#int";
    return std::string(a, strnlen(a, 500));
}
static const char* TraceRoot(HKEY k)
{
    if(k == HKEY_LOCAL_MACHINE) return "HKLM";
    if(k == HKEY_CURRENT_USER) return "HKCU";
    if(k == HKEY_CLASSES_ROOT) return "HKCR";
    if(k == HKEY_USERS) return "HKU";
    return nullptr;
}
static std::mutex g_trace_key_mu;
static std::vector<std::pair<HKEY, std::string>> g_trace_keys;
static std::string TraceKeyName(HKEY k)
{
    if(const char* r = TraceRoot(k))
        return r;
    std::lock_guard<std::mutex> lk(g_trace_key_mu);
    for(const auto& e : g_trace_keys)
        if(e.first == k)
            return e.second;
    char b[24];
    std::snprintf(b, sizeof(b), "key%p", (void*)k);
    return b;
}
static void TraceKeyRemember(HKEY k, const std::string& name)
{
    std::lock_guard<std::mutex> lk(g_trace_key_mu);
    g_trace_keys.emplace_back(k, name);
    if(g_trace_keys.size() > 512)
        g_trace_keys.erase(g_trace_keys.begin());
}
static void TraceLog(const char* api, const std::string& d)
{
    static std::atomic<unsigned> n{0};
    if(++n > 20000)
        return;
    Log(api, d.c_str());
}

using FnRegOpenKeyExW = LSTATUS(WINAPI*)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY);
using FnRegOpenKeyExA = LSTATUS(WINAPI*)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
using FnRegQueryValueExW = LSTATUS(WINAPI*)(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
using FnRegQueryValueExA = LSTATUS(WINAPI*)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
using FnOpenMutexW = HANDLE(WINAPI*)(DWORD, BOOL, LPCWSTR);
using FnOpenMutexA = HANDLE(WINAPI*)(DWORD, BOOL, LPCSTR);
using FnCreateMutexW = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, BOOL, LPCWSTR);
using FnCreateMutexA = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, BOOL, LPCSTR);
using FnOpenEventW = HANDLE(WINAPI*)(DWORD, BOOL, LPCWSTR);
using FnOpenEventA = HANDLE(WINAPI*)(DWORD, BOOL, LPCSTR);
using FnFindWindowW = HWND(WINAPI*)(LPCWSTR, LPCWSTR);
using FnFindWindowA = HWND(WINAPI*)(LPCSTR, LPCSTR);
using FnSnapshot = HANDLE(WINAPI*)(DWORD, DWORD);
using FnLoadLibraryW = HMODULE(WINAPI*)(LPCWSTR);
using FnLoadLibraryA = HMODULE(WINAPI*)(LPCSTR);
using FnLoadLibraryExW = HMODULE(WINAPI*)(LPCWSTR, HANDLE, DWORD);
using FnLoadLibraryExA = HMODULE(WINAPI*)(LPCSTR, HANDLE, DWORD);
static FnRegOpenKeyExW t_RegOpenKeyExW;
static FnRegOpenKeyExA t_RegOpenKeyExA;
static FnRegQueryValueExW t_RegQueryValueExW;
static FnRegQueryValueExA t_RegQueryValueExA;
static FnOpenMutexW t_OpenMutexW;
static FnOpenMutexA t_OpenMutexA;
static FnCreateMutexW t_CreateMutexW;
static FnCreateMutexA t_CreateMutexA;
static FnOpenEventW t_OpenEventW;
static FnOpenEventA t_OpenEventA;
static FnFindWindowW t_FindWindowW;
static FnFindWindowA t_FindWindowA;
static FnSnapshot t_Snapshot;
static FnLoadLibraryW t_LoadLibraryW;
static FnLoadLibraryA t_LoadLibraryA;
static FnLoadLibraryExW t_LoadLibraryExW;
static FnLoadLibraryExA t_LoadLibraryExA;

static std::string TraceValue(DWORD type, const BYTE* data, DWORD n, LSTATUS st)
{
    if(st != ERROR_SUCCESS || !data)
        return "";
    char b[200]{};
    if(type == REG_DWORD && n >= 4)
        std::snprintf(b, sizeof(b), " dword=%lu", *(const DWORD*)data);
    else if((type == REG_SZ || type == REG_EXPAND_SZ) && n)
    {
        std::string v = TraceW((LPCWSTR)data);
        std::snprintf(b, sizeof(b), " sz=%.150s", v.c_str());
    }
    else
        std::snprintf(b, sizeof(b), " type=%lu n=%lu", type, n);
    return b;
}
static std::string TraceValueA(DWORD type, const BYTE* data, DWORD n, LSTATUS st)
{
    if(st != ERROR_SUCCESS || !data)
        return "";
    char b[200]{};
    if(type == REG_DWORD && n >= 4)
        std::snprintf(b, sizeof(b), " dword=%lu", *(const DWORD*)data);
    else if((type == REG_SZ || type == REG_EXPAND_SZ) && n)
        std::snprintf(b, sizeof(b), " sz=%.150s", std::string((const char*)data, strnlen((const char*)data, n)).c_str());
    else
        std::snprintf(b, sizeof(b), " type=%lu n=%lu", type, n);
    return b;
}

static LSTATUS WINAPI H_RegOpenKeyExW(HKEY k, LPCWSTR sub, DWORD o, REGSAM sam, PHKEY out)
{
    const LSTATUS st = t_RegOpenKeyExW(k, sub, o, sam, out);
    const std::string name = TraceKeyName(k) + "\\" + TraceW(sub);
    if(st == ERROR_SUCCESS && out)
        TraceKeyRemember(*out, name);
    TraceLog("trace.reg_open", name + " st=" + std::to_string(st));
    return st;
}
static LSTATUS WINAPI H_RegOpenKeyExA(HKEY k, LPCSTR sub, DWORD o, REGSAM sam, PHKEY out)
{
    const LSTATUS st = t_RegOpenKeyExA(k, sub, o, sam, out);
    const std::string name = TraceKeyName(k) + "\\" + TraceA(sub);
    if(st == ERROR_SUCCESS && out)
        TraceKeyRemember(*out, name);
    TraceLog("trace.reg_open", name + " st=" + std::to_string(st));
    return st;
}
static LSTATUS WINAPI H_RegQueryValueExW(HKEY k, LPCWSTR v, LPDWORD r, LPDWORD type, LPBYTE data, LPDWORD n)
{
    DWORD t = 0;
    const LSTATUS st = t_RegQueryValueExW(k, v, r, type ? type : &t, data, n);
    TraceLog("trace.reg_query", TraceKeyName(k) + " [" + TraceW(v) + "] st=" + std::to_string(st)
                                    + TraceValue(type ? *type : t, data, n ? *n : 0, st));
    return st;
}
static LSTATUS WINAPI H_RegQueryValueExA(HKEY k, LPCSTR v, LPDWORD r, LPDWORD type, LPBYTE data, LPDWORD n)
{
    DWORD t = 0;
    const LSTATUS st = t_RegQueryValueExA(k, v, r, type ? type : &t, data, n);
    TraceLog("trace.reg_query", TraceKeyName(k) + " [" + TraceA(v) + "] st=" + std::to_string(st)
                                    + TraceValueA(type ? *type : t, data, n ? *n : 0, st));
    return st;
}
#define TRACE_NAMED(api, fn, T, call, namefn)                                                          \
    {                                                                                                  \
        const auto r = call;                                                                           \
        const DWORD e = GetLastError();                                                                \
        TraceLog(api, std::string(namefn) + (r ? " ok" : " FAIL") + " err=" + std::to_string(e));     \
        SetLastError(e);                                                                               \
        return r;                                                                                      \
    }
static HANDLE WINAPI H_OpenMutexW(DWORD a, BOOL i, LPCWSTR n) TRACE_NAMED("trace.open_mutex", 0, 0, t_OpenMutexW(a, i, n), TraceW(n))
static HANDLE WINAPI H_OpenMutexA(DWORD a, BOOL i, LPCSTR n) TRACE_NAMED("trace.open_mutex", 0, 0, t_OpenMutexA(a, i, n), TraceA(n))
static HANDLE WINAPI H_CreateMutexW(LPSECURITY_ATTRIBUTES s, BOOL o, LPCWSTR n) TRACE_NAMED("trace.create_mutex", 0, 0, t_CreateMutexW(s, o, n), TraceW(n))
static HANDLE WINAPI H_CreateMutexA(LPSECURITY_ATTRIBUTES s, BOOL o, LPCSTR n) TRACE_NAMED("trace.create_mutex", 0, 0, t_CreateMutexA(s, o, n), TraceA(n))
static HANDLE WINAPI H_OpenEventW(DWORD a, BOOL i, LPCWSTR n) TRACE_NAMED("trace.open_event", 0, 0, t_OpenEventW(a, i, n), TraceW(n))
static HANDLE WINAPI H_OpenEventA(DWORD a, BOOL i, LPCSTR n) TRACE_NAMED("trace.open_event", 0, 0, t_OpenEventA(a, i, n), TraceA(n))
static HWND WINAPI H_FindWindowW(LPCWSTR c, LPCWSTR w) TRACE_NAMED("trace.find_window", 0, 0, t_FindWindowW(c, w), TraceW(c) + " / " + TraceW(w))
static HWND WINAPI H_FindWindowA(LPCSTR c, LPCSTR w) TRACE_NAMED("trace.find_window", 0, 0, t_FindWindowA(c, w), TraceA(c) + " / " + TraceA(w))
static HMODULE WINAPI H_LoadLibraryW(LPCWSTR n) TRACE_NAMED("trace.load_library", 0, 0, t_LoadLibraryW(n), TraceW(n))
static HMODULE WINAPI H_LoadLibraryA(LPCSTR n) TRACE_NAMED("trace.load_library", 0, 0, t_LoadLibraryA(n), TraceA(n))
static HMODULE WINAPI H_LoadLibraryExW(LPCWSTR n, HANDLE h, DWORD f) TRACE_NAMED("trace.load_library", 0, 0, t_LoadLibraryExW(n, h, f), TraceW(n))
static HMODULE WINAPI H_LoadLibraryExA(LPCSTR n, HANDLE h, DWORD f) TRACE_NAMED("trace.load_library", 0, 0, t_LoadLibraryExA(n, h, f), TraceA(n))
static HANDLE WINAPI H_Snapshot(DWORD f, DWORD pid)
{
    const HANDLE h = t_Snapshot(f, pid);
    TraceLog("trace.process_scan", "flags=" + std::to_string(f) + " pid=" + std::to_string(pid));
    return h;
}
#undef TRACE_NAMED

template <typename Fn>
static void TraceHookOne(HMODULE host, const char* dll, const char* func, Fn& real, void* detour)
{
    if(real)
        return;
    /* Real function first so a call racing the patch still works. */
    HMODULE m = GetModuleHandleA(dll);
    if(!m)
        m = LoadLibraryA(dll);
    real = m ? (Fn)GetProcAddress(m, func) : nullptr;
    if(!real)
        return;
    void* prev = PatchHostIat(host, dll, func, detour);
    if(!prev)
    {
        /* Not imported directly by the exe (dynamic lookup, or a different DLL). */
        prev = PatchHostIat(host, "api-ms-win", func, detour);
    }
    Log("trace.hook", (std::string(func) + (prev ? " ok" : " not-imported")).c_str());
}

static void TryHookHostTrace()
{
    static std::atomic<bool> done{false};
    if(!HostIsBiahh() || done.exchange(true))
        return;
    HMODULE host = GetModuleHandleW(nullptr);
    TraceHookOne(host, "advapi32", "RegOpenKeyExW", t_RegOpenKeyExW, (void*)&H_RegOpenKeyExW);
    TraceHookOne(host, "advapi32", "RegOpenKeyExA", t_RegOpenKeyExA, (void*)&H_RegOpenKeyExA);
    TraceHookOne(host, "advapi32", "RegQueryValueExW", t_RegQueryValueExW, (void*)&H_RegQueryValueExW);
    TraceHookOne(host, "advapi32", "RegQueryValueExA", t_RegQueryValueExA, (void*)&H_RegQueryValueExA);
    TraceHookOne(host, "kernel32", "OpenMutexW", t_OpenMutexW, (void*)&H_OpenMutexW);
    TraceHookOne(host, "kernel32", "OpenMutexA", t_OpenMutexA, (void*)&H_OpenMutexA);
    TraceHookOne(host, "kernel32", "CreateMutexW", t_CreateMutexW, (void*)&H_CreateMutexW);
    TraceHookOne(host, "kernel32", "CreateMutexA", t_CreateMutexA, (void*)&H_CreateMutexA);
    TraceHookOne(host, "kernel32", "OpenEventW", t_OpenEventW, (void*)&H_OpenEventW);
    TraceHookOne(host, "kernel32", "OpenEventA", t_OpenEventA, (void*)&H_OpenEventA);
    TraceHookOne(host, "user32", "FindWindowW", t_FindWindowW, (void*)&H_FindWindowW);
    TraceHookOne(host, "user32", "FindWindowA", t_FindWindowA, (void*)&H_FindWindowA);
    TraceHookOne(host, "kernel32", "CreateToolhelp32Snapshot", t_Snapshot, (void*)&H_Snapshot);
    TraceHookOne(host, "kernel32", "LoadLibraryW", t_LoadLibraryW, (void*)&H_LoadLibraryW);
    TraceHookOne(host, "kernel32", "LoadLibraryA", t_LoadLibraryA, (void*)&H_LoadLibraryA);
    TraceHookOne(host, "kernel32", "LoadLibraryExW", t_LoadLibraryExW, (void*)&H_LoadLibraryExW);
    TraceHookOne(host, "kernel32", "LoadLibraryExA", t_LoadLibraryExA, (void*)&H_LoadLibraryExA);
}

static void TryHookHostCreateFile()
{
    if(!HostIsRd3() && !HostIsBiahh())
        return;
    HMODULE host = GetModuleHandleW(nullptr);
    if(!g_create_file_hooked.load())
    {
        void* prev = PatchHostIat(host, "kernel32", "CreateFileW", (void*)&Hook_CreateFileW);
        if(!prev)
            prev = PatchHostIat(host, "api-ms-win-core-file", "CreateFileW", (void*)&Hook_CreateFileW);
        if(!prev)
            Log("gw.createfile_hook", "IAT CreateFileW missing");
        else
        {
            g_create_file_w = (FnCreateFileW)prev;
            g_create_file_hooked.store(true);
            Log("gw.createfile_hook", HostIsBiahh() ? "CreateFileW IAT (HH)" : "CreateFileW IAT (RD3)");
        }
    }
    /* HH also imports CreateFileA — midtro/Events may open ANSI paths only. */
    if(HostIsBiahh() && !g_create_file_a_hooked.load())
    {
        void* prev_a = PatchHostIat(host, "kernel32", "CreateFileA", (void*)&Hook_CreateFileA);
        if(!prev_a)
            Log("gw.createfile_a_hook", "IAT CreateFileA missing");
        else
        {
            g_create_file_a = (FnCreateFileA)prev_a;
            g_create_file_a_hooked.store(true);
            Log("gw.createfile_a_hook", "CreateFileA IAT (HH)");
        }
    }
    TryHookHostTrace();
    if(HostIsBiahh() && !g_read_file)
    {
        /* Real ReadFile first, so a read racing the patch still works. */
        g_read_file = (FnReadFile)GetProcAddress(GetModuleHandleA("kernel32.dll"), "ReadFile");
        void* prev_r = PatchHostIat(host, "kernel32", "ReadFile", (void*)&Hook_ReadFile);
        if(prev_r)
        {
            g_read_file = (FnReadFile)prev_r;
            Log("gw.readfile_hook", "ReadFile IAT (HH)");
        }
        else
            Log("gw.readfile_hook", "IAT ReadFile missing");
    }
}

static void TryHookBinkOpen()
{
    if(!HostIsRd3() && !HostIsBiahh())
        return;
    if(g_bink_hooked.load())
        return;
    HMODULE bink = GetModuleHandleA("binkw32.dll");
    if(!bink)
        bink = LoadLibraryA("binkw32.dll");
    if(!bink)
    {
        Log("rd3.bink_hook", "binkw32.dll not loaded");
        return;
    }
    void* p = (void*)GetProcAddress(bink, "_BinkOpen@8");
    if(!p)
        p = (void*)GetProcAddress(bink, "BinkOpen");
    if(!p)
    {
        Log("rd3.bink_hook", "BinkOpen export missing");
        return;
    }
    /* Prefer IAT patch on the host so early GetProcAddress caches still hit us. */
    HMODULE host = GetModuleHandleW(nullptr);
    void* iat_prev = PatchHostIat(host, "binkw32", "BinkOpen", (void*)&Hook_BinkOpen);
    if(!iat_prev)
        iat_prev = PatchHostIat(host, "binkw32", "_BinkOpen@8", (void*)&Hook_BinkOpen);
    if(iat_prev)
    {
        g_bink_open_tramp = (FnBinkOpen)iat_prev;
        g_bink_hooked.store(true);
        Log("rd3.bink_hook", "BinkOpen IAT patched");
        return;
    }
    if(!InstallJmpHook(p, (void*)&Hook_BinkOpen, g_bink_tramp_bytes, 6))
    {
        Log("rd3.bink_hook", "InstallJmpHook failed");
        return;
    }
    g_bink_open_tramp = (FnBinkOpen)(void*)g_bink_tramp_bytes;
    g_bink_hooked.store(true);
    Log("rd3.bink_hook", "BinkOpen export JMP hooked");
}

static void TrySubmitMarkup(const void* p, std::size_t hint_size)
{
    if(!p)
        return;
    const auto* bytes = (const unsigned char*)p;
    std::size_t n = hint_size;
    if(n == 0)
    {
        if(IsBadReadPtr(p, 16))
            return;
        const bool plain = AmbxPlayer::LooksLikeMarkup(bytes, 16);
        const bool viewer = AmbxXor::LooksLikeViewerScript(bytes, 16);
        /* HH scramble detector matches ordinary ASCII — only use it under biahh. */
        const bool scrambled = HostIsBiahh() && AmbxHh::LooksScrambled(bytes, 16);
        const bool bn = AmbxBn::LooksLikeBn(bytes, 16);
        if(!plain && !viewer && !scrambled && !bn)
            return;
        /* Viewer CHAPTER1 has embedded NULs — need an explicit size when possible. */
        if(viewer)
            return;
        n = strnlen((const char*)bytes, 256u * 1024u);
        if(n < 8 || IsBadReadPtr(p, n))
            return;
    }
    else if(IsBadReadPtr(p, n))
    {
        return;
    }

    std::string decoded;
    const char* submit_ptr = (const char*)bytes;
    std::size_t submit_n = n;
    if(AmbxBn::LooksLikeBn(bytes, n))
    {
        if(!AmbxBn::DecodeToMarkup(bytes, n, decoded) || decoded.empty())
            return;
        submit_ptr = decoded.data();
        submit_n = decoded.size();
    }
    else if(AmbxXor::LooksLikeViewerScript(bytes, n))
    {
        if(!AmbxXor::DecodeToMarkup(bytes, n, decoded) || decoded.empty())
            return;
        submit_ptr = decoded.data();
        submit_n = decoded.size();
        Log("EngineClient.viewer_xor", "amBX key ok");
    }
    else if(!AmbxPlayer::LooksLikeMarkup(bytes, n))
    {
        /* Short event names / binary args — never HH-decode outside biahh. */
        if(!HostIsBiahh())
            return;
        std::string err;
        if(!AmbxHh::TryDecodeToMarkup(bytes, n, decoded, &err) || decoded.empty())
        {
            char miss[96];
            std::snprintf(miss,
                          sizeof(miss),
                          "skip n=%u head=%02X%02X%02X%02X scrambled=%d err=%s",
                          (unsigned)n,
                          bytes[0],
                          bytes[1],
                          bytes[2],
                          bytes[3],
                          AmbxHh::LooksScrambled(bytes, n) ? 1 : 0,
                          err.empty() ? "-" : err.c_str());
            Log("EngineClient.undecoded", miss);
            return;
        }
        submit_ptr = decoded.data();
        submit_n = decoded.size();
        Log("EngineClient.hh_decode", err.empty() ? "ok" : err.c_str());
    }
    const AmbxPlayer::SubmitResult r = g_session.Submit(submit_ptr, submit_n, t_send_conn);
    char detail[192];
    std::snprintf(detail,
                  sizeof(detail),
                  "markup ok=%d objs=%d exp=%s",
                  r.ok ? 1 : 0,
                  r.objects,
                  r.experiences.empty() ? "-" : r.experiences.front().c_str());
    Log("EngineClient.markup", detail);
}

/** OneShot demos: load CONTENT/CHAPTER1.AMBX from the host EXE, XOR-decode, submit. */
static std::atomic<bool> g_viewer_chapter_loaded{false};

static void TryLoadViewerChapter1()
{
    if(g_viewer_chapter_loaded.exchange(true))
        return;
    HMODULE host = GetModuleHandleW(nullptr);
    if(!host)
        return;
    HRSRC hrs = FindResourceA(host, "CHAPTER1.AMBX", "CONTENT");
    if(!hrs)
    {
        Log("viewer.chapter1", "no CONTENT/CHAPTER1.AMBX resource");
        g_viewer_chapter_loaded = false;
        return;
    }
    const DWORD sz = SizeofResource(host, hrs);
    HGLOBAL hg = LoadResource(host, hrs);
    const void* data = hg ? LockResource(hg) : nullptr;
    if(!data || sz < 16)
    {
        Log("viewer.chapter1", "resource empty");
        g_viewer_chapter_loaded = false;
        return;
    }
    std::string decoded;
    if(!AmbxXor::DecodeToMarkup(data, (std::size_t)sz, decoded))
    {
        Log("viewer.chapter1", "XOR decode failed");
        g_viewer_chapter_loaded = false;
        return;
    }
    const AmbxPlayer::SubmitResult r = g_session.Submit(decoded.data(), decoded.size());
    char d[160];
    std::snprintf(d,
                  sizeof(d),
                  "n=%lu ok=%d objs=%d exp=%s",
                  (unsigned long)sz,
                  r.ok ? 1 : 0,
                  r.objects,
                  r.experiences.empty() ? "-" : r.experiences.front().c_str());
    Log("viewer.chapter1", d);
    EnsureRenderThread();
}

/* ---- Flat fn-table wrappers (proxy) ----
 * Core / AppClient / EngineClient are flat pointer tables, not COM vtbls. */

using FlatFn = std::uint32_t(__cdecl*)(void* self, void* a1, void* a2, void* a3, void* a4, void* a5,
                                       void* a6);

struct FlatIface
{
    FlatFn fn[32];
};

struct ProxyFlat
{
    FlatFn fn[32];
    FlatFn* real; /* Philips table */
    const char* tag;
};

static ProxyFlat* WrapEngine(FlatFn* real);
static ProxyFlat* WrapApp(FlatFn* real);
static ProxyFlat* WrapCore(FlatFn* real);

static void SniffArgs(void* a1, void* a2, void* a3, void* a4)
{
    TrySubmitAmbxPath(a1);
    TrySubmitAmbxPath(a2);
    TrySubmitAmbxPath(a3);
    TrySubmitAmbxPath(a4);
    TryPlayHhEventName(a1);
    TryPlayHhEventName(a2);
    TryPlayHhEventName(a3);
    TryPlayHhEventName(a4);
    TryPlayHhMovieName(a1);
    TryPlayHhMovieName(a2);
    TryPlayHhMovieName(a3);
    TryPlayHhMovieName(a4);
    TrySubmitMarkup(a1, 0);
    TrySubmitMarkup(a2, 0);
    TrySubmitMarkup(a3, 0);
    TrySubmitMarkup(a4, 0);
}

template <int Slot>
static std::uint32_t __cdecl Proxy_Forward(void* self, void* a1, void* a2, void* a3, void* a4, void* a5,
                                           void* a6)
{
    auto* p = (ProxyFlat*)self;
    char d[128];
    std::snprintf(d, sizeof(d), "%s slot[%d] a1=%p a2=%p", p->tag, Slot, a1, a2);
    Log("proxy.call", d);
    SniffArgs(a1, a2, a3, a4);
    return p->real[Slot](p->real, a1, a2, a3, a4, a5, a6);
}

static std::uint32_t __cdecl Proxy_RegisterApp(void* self, void* outBuf, void* a2, void* a3, void* a4,
                                               void* a5, void* a6)
{
    auto* p = (ProxyFlat*)self;
    Log("proxy.RegisterApp", p->tag);
    void* app = nullptr;
    const std::uint32_t st = p->real[5](p->real, &app, a2, a3, a4, a5, a6);
    if(outBuf)
    {
        if(app)
            *(void**)outBuf = WrapApp((FlatFn*)app);
        else
            *(void**)outBuf = nullptr;
    }
    if(a2 && !IsBadReadPtr(a2, 4))
        TryHhBootstrap((const char*)a2);
    else
        TryHhBootstrap(nullptr);
    if(AllowExtHooks())
    {
        TryHookFspextFunctionTwo();
        EnsureExtHookPoller();
    }
    return st;
}

/* Philips ApplicationClient1::ConnectEngine(self, p1, p2, p3, out, timeout_ms):
 * the OUT pointer is the 4th argument (ambxrt: `push timeout; push &eng; push 0;
 * push 0; push 0; push app`). p1..p3 feed the engine object; keep them as-is. */
static std::uint32_t __cdecl Proxy_ConnectEngine(void* self, void* p1, void* p2, void* p3, void* out,
                                                 void* timeout, void* a6)
{
    auto* p = (ProxyFlat*)self;
    char d[128];
    std::snprintf(d, sizeof(d), "%s p1=%p p2=%p p3=%p out=%p timeout=%p", p->tag, p1, p2, p3, out, timeout);
    Log("proxy.ConnectEngine", d);
    void* eng = nullptr;
    const std::uint32_t st = p->real[2](p->real, p1, p2, p3, &eng, timeout, a6);
    if(out && !IsBadWritePtr(out, sizeof(void*)))
    {
        if(eng)
        {
            *(void**)out = WrapEngine((FlatFn*)eng);
            EnsureRenderThread();
            TryLoadViewerChapter1();
        }
        else
            *(void**)out = nullptr;
    }
    std::snprintf(d, sizeof(d), "status=0x%X eng=%p", st, eng);
    Log("proxy.ConnectEngine.result", d);
    if(AllowExtHooks())
    {
        TryHookFspextFunctionTwo();
        EnsureExtHookPoller();
    }
    return st;
}

static void FillProxyForwards(ProxyFlat* w)
{
    w->fn[0] = &Proxy_Forward<0>;
    w->fn[1] = &Proxy_Forward<1>;
    w->fn[2] = &Proxy_Forward<2>;
    w->fn[3] = &Proxy_Forward<3>;
    w->fn[4] = &Proxy_Forward<4>;
    w->fn[5] = &Proxy_Forward<5>;
    w->fn[6] = &Proxy_Forward<6>;
    w->fn[7] = &Proxy_Forward<7>;
    w->fn[8] = &Proxy_Forward<8>;
    w->fn[9] = &Proxy_Forward<9>;
    w->fn[10] = &Proxy_Forward<10>;
    w->fn[11] = &Proxy_Forward<11>;
    w->fn[12] = &Proxy_Forward<12>;
    w->fn[13] = &Proxy_Forward<13>;
    w->fn[14] = &Proxy_Forward<14>;
    w->fn[15] = &Proxy_Forward<15>;
    w->fn[16] = &Proxy_Forward<16>;
    w->fn[17] = &Proxy_Forward<17>;
    w->fn[18] = &Proxy_Forward<18>;
    w->fn[19] = &Proxy_Forward<19>;
    w->fn[20] = &Proxy_Forward<20>;
    w->fn[21] = &Proxy_Forward<21>;
    w->fn[22] = &Proxy_Forward<22>;
    w->fn[23] = &Proxy_Forward<23>;
    w->fn[24] = &Proxy_Forward<24>;
    w->fn[25] = &Proxy_Forward<25>;
    w->fn[26] = &Proxy_Forward<26>;
    w->fn[27] = &Proxy_Forward<27>;
    w->fn[28] = &Proxy_Forward<28>;
    w->fn[29] = &Proxy_Forward<29>;
    w->fn[30] = &Proxy_Forward<30>;
    w->fn[31] = &Proxy_Forward<31>;
}

static ProxyFlat* WrapEngine(FlatFn* real)
{
    if(!real)
        return nullptr;
    auto* w = new (std::nothrow) ProxyFlat{};
    if(!w)
        return nullptr;
    w->real = real;
    w->tag = "EngineClient";
    FillProxyForwards(w);
    /* Slot 1 is data (sub-interface pointer), not a method — pass it through. */
    w->fn[1] = real[1];
    return w;
}

static ProxyFlat* WrapApp(FlatFn* real)
{
    if(!real)
        return nullptr;
    auto* w = new (std::nothrow) ProxyFlat{};
    if(!w)
        return nullptr;
    w->real = real;
    w->tag = "AppClient";
    FillProxyForwards(w);
    w->fn[1] = real[1]; /* data: sub-interface pointer */
    w->fn[2] = &Proxy_ConnectEngine;
    return w;
}

static ProxyFlat* WrapCore(FlatFn* real)
{
    if(!real)
        return nullptr;
    auto* w = new (std::nothrow) ProxyFlat{};
    if(!w)
        return nullptr;
    w->real = real;
    w->tag = "Core";
    FillProxyForwards(w);
    w->fn[5] = &Proxy_RegisterApp;
    return w;
}

/* ---- Local fake Core / AppClient / EngineClient ----
 * ambxrt loads methods as flat fn-pointer tables: `mov ecx,[edi+14h]; call ecx`
 * (edi = interface pointer). Not COM vtbl-at-[0] objects. */

static FlatIface g_engine_table{};
/* Each ConnectEngine is its own connection, as in Philips' engine (HH opens one
 * per cutscene, and a second movie may run while the first still plays). The
 * first connection is g_engine_table itself (connection 0); later ones are
 * copies of it. They are never freed: a game may still call one after release. */
struct EngineConn
{
    FlatIface table;
    int conn = 0;
};
static std::mutex g_engine_conn_mu;
static std::vector<EngineConn*> g_engine_conns;
static bool g_engine_table_given = false;

static bool IsEngineSelf(const void* self, int* conn = nullptr)
{
    if(self == &g_engine_table)
    {
        if(conn)
            *conn = 0;
        return true;
    }
    std::lock_guard<std::mutex> lock(g_engine_conn_mu);
    for(const EngineConn* e : g_engine_conns)
        if(self == &e->table)
        {
            if(conn)
                *conn = e->conn;
            return true;
        }
    return false;
}

static int EngineConnOf(const void* self)
{
    int conn = 0;
    IsEngineSelf(self, &conn);
    return conn;
}

static FlatIface* NewEngineConnection()
{
    std::lock_guard<std::mutex> lock(g_engine_conn_mu);
    if(!g_engine_table_given)
    {
        g_engine_table_given = true;
        return &g_engine_table;
    }
    auto* e = new EngineConn{};
    e->table = g_engine_table;
    e->conn = (int)g_engine_conns.size() + 1;
    g_engine_conns.push_back(e);
    return &e->table;
}
static FlatIface g_app_table{};
static FlatIface g_core_table{};
static FlatIface g_device_table{}; /* legacy shared face — prefer per-device FlatLight */
/* App[1] / Engine[1] hold a pointer to a small sub-interface object (Philips
 * ctor 0x10026b70, 4 methods) — data, not a function. */
static FlatIface g_app_sub_table{};
static FlatIface g_engine_sub_table{};
static bool g_tables_ready = false;

/** Loc bitmask 0..511 (EVERYWHERE..C); height bitmask 0..15. */
static bool LooksLikeLocHeight(std::uintptr_t loc, std::uintptr_t height)
{
    return loc <= 0x1FFu && height <= 0x1Fu;
}

static float FlatArgFloat(void* p)
{
    float f = 0.f;
    std::memcpy(&f, &p, sizeof(float));
    return f;
}

enum class FlatDevKind : std::uint8_t
{
    Light = 1,
    Fan = 2,
    Rumble = 3
};

/** Per-location light/fan/rumble — flat fn table at [0] (CamBXCOM style). */
struct FlatDevice
{
    FlatFn fn[32];
    FlatDevKind kind = FlatDevKind::Light;
    std::uint32_t loc = 0;
    std::uint32_t height = 0;
    float r = 0.f, g = 0.f, b = 0.f;
    float intensity = 0.f;
    int enabled = 0; /* amBX_state::ENABLED */
};

static std::uint32_t __cdecl Flat_LightRelease(void* self, void*, void*, void*, void*, void*, void*)
{
    delete static_cast<FlatDevice*>(self);
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_LightSetCol(void* self, void* a1, void* a2, void* a3, void*, void*, void*)
{
    auto* d = static_cast<FlatDevice*>(self);
    if(!d || d->kind != FlatDevKind::Light)
        return kStatusOk;
    d->r = FlatArgFloat(a1);
    d->g = FlatArgFloat(a2);
    d->b = FlatArgFloat(a3);
    /* Sticky exclusive menu blocks live overlay — drop it on first GameAmbience paint. */
    if(HostIsRd3())
        Rd3DropStickyMenu("setCol");
    EnsureRenderThread();
    g_session.LiveSetLightMask(d->loc, d->r, d->g, d->b, d->height);
    char detail[96];
    std::snprintf(detail,
                  sizeof(detail),
                  "loc=0x%X rgb=%.2f,%.2f,%.2f",
                  d->loc,
                  d->r,
                  d->g,
                  d->b);
    Log("Light.setCol", detail);
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_LightGetCol(void* self, void* a1, void* a2, void* a3, void*, void*, void*)
{
    auto* d = static_cast<FlatDevice*>(self);
    if(!d || d->kind != FlatDevKind::Light)
        return kStatusOk;
    if(a1 && !IsBadWritePtr(a1, sizeof(float)))
        *(float*)a1 = d->r;
    if(a2 && !IsBadWritePtr(a2, sizeof(float)))
        *(float*)a2 = d->g;
    if(a3 && !IsBadWritePtr(a3, sizeof(float)))
        *(float*)a3 = d->b;
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_DevGetLocation(void* self, void* a1, void*, void*, void*, void*, void*)
{
    auto* d = static_cast<FlatDevice*>(self);
    if(d && a1 && !IsBadWritePtr(a1, sizeof(std::uint32_t)))
        *(std::uint32_t*)a1 = d->loc ? d->loc : 1u;
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_DevGetEnabled(void* self, void* a1, void*, void*, void*, void*, void*)
{
    auto* d = static_cast<FlatDevice*>(self);
    if(a1 && !IsBadWritePtr(a1, sizeof(std::uint32_t)))
        *(std::uint32_t*)a1 = d ? (std::uint32_t)d->enabled : 0u;
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_DevSetEnabled(void* self, void* a1, void*, void*, void*, void*, void*)
{
    auto* d = static_cast<FlatDevice*>(self);
    if(d)
        d->enabled = ((std::uintptr_t)a1) ? 0 : 1; /* bool → ENABLED/DISABLED */
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_FanSetIntensity(void* self, void* a1, void*, void*, void*, void*, void*)
{
    auto* d = static_cast<FlatDevice*>(self);
    if(!d || d->kind != FlatDevKind::Fan)
        return kStatusOk;
    d->intensity = FlatArgFloat(a1);
    if(HostIsRd3())
        Rd3DropStickyMenu("setFan");
    EnsureRenderThread();
    /* Fan loc → nearest compass name via mask paint on aux only; use N as stand-in name path. */
    int cells[9];
    int n = 0;
    AmbxCube::LocationToCompassCells(d->loc, cells, &n);
    static const char* kNames[9] = {"NW", "N", "NE", "W", "C", "E", "SW", "S", "SE"};
    for(int i = 0; i < n; ++i)
        g_session.LiveSetFan(kNames[cells[i]], d->intensity);
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_RumbleSet(void* self, void* a1, void* a2, void* a3, void*, void*, void*)
{
    auto* d = static_cast<FlatDevice*>(self);
    if(!d || d->kind != FlatDevKind::Rumble)
        return kStatusOk;
    const char* wave = nullptr;
    if(a1 && !IsBadReadPtr(a1, 4))
        wave = (const char*)a1;
    const float speed = FlatArgFloat(a2);
    const float intensity = FlatArgFloat(a3);
    d->intensity = intensity;
    if(HostIsRd3())
        Rd3DropStickyMenu("setRumble");
    EnsureRenderThread();
    int cells[9];
    int n = 0;
    AmbxCube::LocationToCompassCells(d->loc, cells, &n);
    static const char* kNames[9] = {"NW", "N", "NE", "W", "C", "E", "SW", "S", "SE"};
    for(int i = 0; i < n; ++i)
        g_session.LiveSetRumble(kNames[cells[i]], wave, speed, intensity);
    return kStatusOk;
}

static void InitFlatDeviceFns(FlatDevice* d)
{
    for(int i = 0; i < 32; ++i)
        d->fn[i] = &Flat_DevGetEnabled;
    d->fn[0] = &Flat_LightRelease;
    if(d->kind == FlatDevKind::Light)
    {
        d->fn[1] = &Flat_LightSetCol;
        d->fn[2] = &Flat_LightGetCol;
        d->fn[5] = &Flat_DevGetLocation;
        d->fn[6] = &Flat_DevSetEnabled;
        d->fn[7] = &Flat_DevGetEnabled;
    }
    else if(d->kind == FlatDevKind::Fan)
    {
        d->fn[1] = &Flat_FanSetIntensity;
        d->fn[3] = &Flat_DevGetLocation;
        d->fn[4] = &Flat_DevGetEnabled;
        d->fn[5] = &Flat_DevSetEnabled;
    }
    else
    {
        d->fn[1] = &Flat_RumbleSet;
        d->fn[3] = &Flat_DevGetLocation;
        d->fn[4] = &Flat_DevGetEnabled;
        d->fn[5] = &Flat_DevSetEnabled;
    }
}

static FlatDevice* AllocFlatDevice(FlatDevKind kind, std::uint32_t loc, std::uint32_t height)
{
    auto* d = new (std::nothrow) FlatDevice{};
    if(!d)
        return nullptr;
    d->kind = kind;
    d->loc = loc;
    d->height = height;
    d->enabled = 0;
    InitFlatDeviceFns(d);
    return d;
}

/**
 * Spoof createLight/Fan/Rumble so RD3/HH Options + GameAmbience see a virtual room.
 * Returns per-location devices with real setCol (not a shared stub table).
 */
static FlatDevice* TryAllocDeviceFromArgs(void* a1, void* a2, void* a3, void* a4, FlatDevKind kind,
                                          void** out_slot)
{
    *out_slot = nullptr;
    const auto u1 = (std::uintptr_t)a1;
    const auto u2 = (std::uintptr_t)a2;
    const auto u3 = (std::uintptr_t)a3;
    if(LooksLikeLocHeight(u1, u2) && a3 && !IsBadWritePtr(a3, sizeof(void*)))
    {
        *out_slot = a3;
        return AllocFlatDevice(kind, (std::uint32_t)u1, (std::uint32_t)u2);
    }
    if(a1 && !IsBadWritePtr(a1, sizeof(void*)) && LooksLikeLocHeight(u2, u3))
    {
        *out_slot = a1;
        return AllocFlatDevice(kind, (std::uint32_t)u2, (std::uint32_t)u3);
    }
    if(LooksLikeLocHeight(u1, u3) && a4 && !IsBadWritePtr(a4, sizeof(void*)))
    {
        *out_slot = a4;
        return AllocFlatDevice(kind, (std::uint32_t)u1, (std::uint32_t)u3);
    }
    return nullptr;
}

template <int DevSlot>
static std::uint32_t __cdecl Flat_CreateDeviceSlot(void* /*self*/,
                                                   void* a1,
                                                   void* a2,
                                                   void* a3,
                                                   void* a4,
                                                   void*,
                                                   void*)
{
    FlatDevKind kind = FlatDevKind::Light;
    if(DevSlot == 2)
        kind = FlatDevKind::Fan;
    else if(DevSlot == 3)
        kind = FlatDevKind::Rumble;
    void* out_slot = nullptr;
    FlatDevice* dev = TryAllocDeviceFromArgs(a1, a2, a3, a4, kind, &out_slot);
    if(dev && out_slot)
    {
        *(void**)out_slot = dev;
        char d[96];
        std::snprintf(d,
                      sizeof(d),
                      "kind=%u loc=0x%X height=0x%X",
                      (unsigned)kind,
                      dev->loc,
                      dev->height);
        Log("rd3.spoof", d);
        return kStatusOk;
    }
    return kStatusOk;
}

/** Device getEnabled / getLocation — ENABLED is 0 in amBX_state. */
static std::uint32_t __cdecl Flat_DeviceQuery(void* self,
                                              void* a1,
                                              void* a2,
                                              void* /*a3*/,
                                              void* /*a4*/,
                                              void*,
                                              void*)
{
    /* Per-device objects use typed fns; this remains for the legacy shared table. */
    if(self && self != &g_device_table)
    {
        auto* d = static_cast<FlatDevice*>(self);
        if(a1 && !IsBadWritePtr(a1, sizeof(std::uint32_t)) && !a2)
        {
            *(std::uint32_t*)a1 = (std::uint32_t)d->enabled;
            return kStatusOk;
        }
        if(a1 && !IsBadWritePtr(a1, sizeof(std::uint32_t)))
            *(std::uint32_t*)a1 = d->loc ? d->loc : 1u;
        return kStatusOk;
    }
    if(a1 && !IsBadWritePtr(a1, sizeof(std::uint32_t)) && !a2)
    {
        *(std::uint32_t*)a1 = 0; /* amBX_state::ENABLED */
        return kStatusOk;
    }
    if(a1 && !IsBadWritePtr(a1, sizeof(std::uint32_t)))
    {
        auto* v = (std::uint32_t*)a1;
        if(*v == 0 || *v > 0x1FFu)
            *v = 1;
    }
    if(a2 && !IsBadWritePtr(a2, sizeof(std::uint32_t)))
    {
        auto* h = (std::uint32_t*)a2;
        if(*h == 0 || *h > 0x1Fu)
            *h = 1;
    }
    return kStatusOk;
}

template <int Slot>
static std::uint32_t __cdecl Flat_NopSlot(void* self, void* a1, void* a2, void* a3, void* a4, void* a5, void* a6)
{
    const char* tag = "flat";
    if(IsEngineSelf(self))
        tag = "Engine";
    else if(self == &g_app_table)
        tag = "App";
    else if(self == &g_core_table)
        tag = "Core";
    else if(self == &g_device_table)
        tag = "Device";
    else if(self == &g_app_sub_table)
        tag = "AppSub";
    else if(self == &g_engine_sub_table)
        tag = "EngineSub";
    /* OneShotMediaPlayer may pass script bytes + length (a2); CHAPTER1.AMBX has
     * embedded NULs so strnlen-based probing alone misses it. */
    auto hint_from = [](void* maybe) -> std::size_t {
        const auto v = (std::uintptr_t)maybe;
        if(v >= 8 && v <= 512u * 1024u)
            return (std::size_t)v;
        return 0;
    };
    auto peek = [](void* p, char* out, std::size_t out_n) {
        out[0] = 0;
        if(!p || IsBadReadPtr(p, 8) || out_n < 8)
            return;
        const auto* c = (const char*)p;
        if((unsigned char)c[0] >= 0x20 && (unsigned char)c[0] < 0x7f && c[1] != 0)
        {
            const std::size_t n = strnlen(c, 48);
            if(n >= 3 && !IsBadReadPtr(c, n + 1))
                std::snprintf(out, out_n, "%.*s", (int)n, c);
        }
    };
    char s1[56]{}, s2[56]{};
    peek(a1, s1, sizeof(s1));
    peek(a2, s2, sizeof(s2));
    char d[256];
    std::snprintf(d,
                  sizeof(d),
                  "%s slot[%d] a1=%p a2=%p a3=%p a4=%p a5=%p a6=%p hint=%u s1=%s s2=%s",
                  tag,
                  Slot,
                  a1,
                  a2,
                  a3,
                  a4,
                  a5,
                  a6,
                  (unsigned)hint_from(a2),
                  s1[0] ? s1 : "-",
                  s2[0] ? s2 : "-");
    /* Some games poll status slots hundreds of times a second (RD3: Engine
     * slots 5/6): log the first calls of each, then one line per 2000. */
    {
        static std::atomic<unsigned> s_calls[8];
        const int ti = IsEngineSelf(self) ? 1 : self == &g_app_table ? 2 : self == &g_core_table ? 3
                       : self == &g_device_table ? 4 : self == &g_app_sub_table ? 5
                       : self == &g_engine_sub_table ? 6 : 0;
        const unsigned c = ++s_calls[ti];
        if(c <= 20)
            Log("local.call", d);
        else if(c % 2000 == 0)
        {
            char rep[320];
            std::snprintf(rep, sizeof(rep), "%s (x%u)", d, c);
            Log("local.call", rep);
        }
    }
    /* Device iface queries go through Flat_DeviceQuery / FlatDevice setCol. */
    TrySubmitAmbxPath(a1);
    TrySubmitAmbxPath(a2);
    TrySubmitAmbxPath(a3);
    TrySubmitAmbxPath(a4);
    TryPlayHhEventName(a1);
    TryPlayHhEventName(a2);
    TryPlayHhEventName(a3);
    TryPlayHhEventName(a4);
    TryPlayHhMovieName(a1);
    TryPlayHhMovieName(a2);
    TryPlayHhMovieName(a3);
    TryPlayHhMovieName(a4);
    TryPlayRd3ScriptName(a1);
    TryPlayRd3ScriptName(a2);
    TryPlayRd3ScriptName(a3);
    TryPlayRd3ScriptName(a4);
    TrySubmitMarkup(a1, hint_from(a2));
    TrySubmitMarkup(a2, hint_from(a3));
    TrySubmitMarkup(a3, 0);
    TrySubmitMarkup(a4, 0);
    return kStatusOk;
}

/* Engine [5] = movie seek, [6] = movie time (Philips ambxrt.dll IamBX_Movie::seek:
 * it reads [6], and calls [5] only when the video is more than 200 ms away).
 *   [5](self, ms_lo, ms_hi, timeout)   [6](self, int64_t* ms_out, timeout) */
static std::uint32_t __cdecl Flat_EngineMovieSeek(void* self, void* a1, void* a2, void* a3, void* a4, void* a5, void* a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    const int conn = EngineConnOf(self);
    const std::int64_t ms = (std::int64_t)(((std::uint64_t)(std::uintptr_t)a2 << 32) | (std::uint32_t)(std::uintptr_t)a1);
    const std::int64_t was = g_session.MovieTimeMs(conn);
    static std::atomic<unsigned> s_calls{0};
    const unsigned n = ++s_calls;
    if(n <= 10 || n % 500 == 0)
    {
        char d[96];
        std::snprintf(d, sizeof(d), "asked %lld ms, movie at %lld (call %u)", (long long)ms, (long long)was, n);
        Log("movie.seek_call", d);
    }
    if(g_session.SeekMovie(ms, 0, conn))
    {
        static std::atomic<unsigned> s_moves{0};
        const unsigned c = ++s_moves;
        if(c <= 20 || c % 200 == 0)
        {
            char d[96];
            std::snprintf(d, sizeof(d), "%lld ms (was %lld) x%u", (long long)ms, (long long)was, c);
            Log("movie.seek", d);
        }
    }
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_EngineMovieTime(void* self, void* a1, void* a2, void* a3, void* a4, void* a5, void* a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    std::int64_t t = -1;
    if(a1 && !IsBadWritePtr(a1, sizeof(std::int64_t)))
    {
        t = g_session.MovieTimeMs(EngineConnOf(self));
        *(std::int64_t*)a1 = t < 0 ? 0 : t;
    }
    static std::atomic<unsigned> s_calls{0};
    const unsigned c = ++s_calls;
    if(c <= 10 || c % 500 == 0)
    {
        char d[96];
        std::snprintf(d, sizeof(d), "answered %lld ms (call %u)", (long long)t, c);
        Log("movie.time", d);
    }
    return kStatusOk;
}

/* Core [1] = system version text, [2] = text for an error code. Both return a
 * char* (not a status): Far Cry 2 logs "connected to amBX System version %s"
 * with [1] straight after amBX_Init1, and [2] on failures. */
static std::uint32_t __cdecl Flat_CoreVersionText(void*, void*, void*, void*, void*, void*, void*)
{
    static const char kVersion[] = "1.1.0 (OpenRGB)";
    Log("local.CoreVersion", kVersion);
    return (std::uint32_t)(std::uintptr_t)kVersion;
}

static std::uint32_t __cdecl Flat_CoreErrorText(void*, void* code, void*, void*, void*, void*, void*)
{
    static const char kText[] = "amBX error";
    char d[48];
    std::snprintf(d, sizeof(d), "code=%u", (unsigned)(std::uintptr_t)code);
    Log("local.CoreErrorText", d);
    return (std::uint32_t)(std::uintptr_t)kText;
}

/* Engine [8] / [9]: Philips sends op 11 with 1 / 0. Measured on Philips' engine:
 * the movie clock stops and the devices keep what they show (the BBB demo). */
static std::uint32_t __cdecl Flat_EngineMovieHold(void* self, void*, void*, void*, void*, void*, void*)
{
    g_session.HoldMovie(true, EngineConnOf(self));
    Log("movie.hold", "-");
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_EngineMovieRelease(void* self, void*, void*, void*, void*, void*, void*)
{
    g_session.HoldMovie(false, EngineConnOf(self));
    Log("movie.release", "-");
    return kStatusOk;
}

/* Engine [10] / [11] = IamBX_Movie::setFrozen(true / false) (Philips ambxrt.dll),
 * op 12 with 1 / 0. Measured: the clock stops and the devices go dark (HH). */
static std::uint32_t __cdecl Flat_EngineMovieFreeze(void* self, void*, void*, void*, void*, void*, void*)
{
    g_session.FreezeMovie(true, EngineConnOf(self));
    Log("movie.freeze", "-");
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_EngineMovieUnfreeze(void* self, void*, void*, void*, void*, void*, void*)
{
    g_session.FreezeMovie(false, EngineConnOf(self));
    Log("movie.unfreeze", "-");
    return kStatusOk;
}

/* Keep un-slotted name for any leftover refs. */
static std::uint32_t __cdecl Flat_Nop(void* self, void* a1, void* a2, void* a3, void* a4, void* a5, void* a6)
{
    return Flat_NopSlot<0>(self, a1, a2, a3, a4, a5, a6);
}

/* Philips ApplicationClient1::ConnectEngine(self, p1, p2, p3, out, timeout_ms).
 * The engine goes into the 4th argument. Older builds of this file wrote it to
 * p1 (always 0), so games got status OK with a NULL engine and never called it. */
static std::uint32_t __cdecl Flat_ConnectEngine(void*, void* p1, void* p2, void* p3, void* out, void* timeout,
                                                void*)
{
    char d[128];
    std::snprintf(d, sizeof(d), "p1=%p p2=%p p3=%p out=%p timeout=%p", p1, p2, p3, out, timeout);
    Log("local.ConnectEngine", d);
    if(out && !IsBadWritePtr(out, sizeof(void*)))
        *(void**)out = NewEngineConnection();
    else if(p1 && (std::uintptr_t)p1 > 0xFFFFu && !IsBadWritePtr(p1, sizeof(void*)))
        *(void**)p1 = NewEngineConnection(); /* non-Philips caller fallback */
    else
        return 0x7D2; /* Philips: NULL out → 2002 */
    EnsureRenderThread();
    TryLoadViewerChapter1();
    if(AllowExtHooks())
    {
        TryHookFspextFunctionTwo();
        EnsureExtHookPoller();
    }
    return kStatusOk;
}

/** HH diagnostic: copy the in-memory UAmBXManager native code region to
 *  %TEMP%\openrgb_ambx_hhcode_<pid>.bin so amBXIsAvailable can be read. Reads only;
 *  nothing in the game or on disk is changed. File stays local (never commit). */
static void DumpHhAmbxCode()
{
    static std::atomic<bool> done{false};
    if(!HostIsBiahh() || done.exchange(true))
        return;
    auto* base = (const std::uint8_t*)GetModuleHandleW(nullptr);
    if(!base)
        return;
    /* Steam build: table entry {name*, fn} at VA 0x1a4b3b8 names amBXIsAvailable
     * (fn 0x703860, image base 0x400000). Check it before trusting the range. */
    const std::uintptr_t img = 0x400000;
    const auto* entry = (const std::uint32_t*)(base + (0x1a4b3b8 - img));
    if(IsBadReadPtr(entry, 8))
    {
        Log("hh.codedump", "table unreadable");
        return;
    }
    const std::uint32_t fn_va = entry[1];
    const std::uint32_t name_va = entry[0];
    const auto* name = (const wchar_t*)(base + (name_va - img));
    if(name_va < img || IsBadReadPtr(name, 64) || wcsncmp(name, L"intUAmBXManagerexecamBXIsAvailable", 34) != 0)
    {
        Log("hh.codedump", "table mismatch (different build)");
        return;
    }
    const std::uintptr_t lo = 0x700000, hi = 0x730000;
    const std::uint8_t* src = base + (lo - img);
    if(IsBadReadPtr(src, hi - lo))
    {
        Log("hh.codedump", "range unreadable");
        return;
    }
    char tmp[MAX_PATH]{};
    GetTempPathA(MAX_PATH, tmp);
    char path[MAX_PATH * 2];
    std::snprintf(path, sizeof(path), "%sopenrgb_ambx_hhcode_%lu.bin", tmp, GetCurrentProcessId());
    FILE* f = _fsopen(path, "wb", _SH_DENYNO);
    if(!f)
        return;
    std::fwrite(src, 1, hi - lo, f);
    std::fclose(f);
    char d[MAX_PATH * 2 + 64];
    std::snprintf(d, sizeof(d), "va=%#x..%#x isAvailable=%#x base=%p -> %s", (unsigned)lo, (unsigned)hi,
                  (unsigned)fn_va, (const void*)base, path);
    Log("hh.codedump", d);
}

static std::atomic<bool> g_torn_down{false};

static std::uint32_t __cdecl Flat_RegisterApp(void* self, void* outBuf, void* appName, void* appVer, void* a4,
                                              void* a5, void* a6)
{
    char d[256];
    std::snprintf(d,
                  sizeof(d),
                  "name=%s ver=%s self=%p out=%p a4=%p a5=%p a6=%p",
                  appName ? (const char*)appName : "-",
                  appVer ? (const char*)appVer : "-",
                  self,
                  outBuf,
                  a4,
                  a5,
                  a6);
    Log("local.RegisterApp", d);
    /* A game that released amBX and registers again starts from black, not
     * from what was left in the scene. */
    if(g_torn_down.exchange(false))
        g_session.Clear();
    if(outBuf)
        *(void**)outBuf = &g_app_table;
    EnsureRenderThread();
    TryHhBootstrap(appName ? (const char*)appName : nullptr);
    DumpHhAmbxCode();
    TryRd3Bootstrap(appName ? (const char*)appName : nullptr);
    TryLoadViewerChapter1();
    if(AllowExtHooks())
    {
        TryHookFspextFunctionTwo();
        EnsureExtHookPoller();
    }
    return kStatusOk;
}

/** IamBX Event/Movie object — createEvent/Movie(data,size,out) then Play(). */
struct FlatScript
{
    FlatFn fn[32];
    std::string data;
    bool is_movie = false;
};

static std::uint32_t __cdecl Flat_ScriptRelease(void* self, void*, void*, void*, void*, void*, void*)
{
    delete static_cast<FlatScript*>(self);
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_ScriptPlay(void* self, void*, void*, void*, void*, void*, void*)
{
    auto* s = static_cast<FlatScript*>(self);
    if(!s || s->data.empty())
        return kStatusOk;
    Log(s->is_movie ? "hh.movie_play" : "hh.event_play",
        s->is_movie ? "Movie.Play" : "Event.Play");
    if(g_hh_cinematic_sticky.load())
    {
        g_session.Clear();
        g_hh_cinematic_sticky.store(false);
        Log("hh.clear", "script_play");
    }
    EnsureRenderThread();
    TrySubmitMarkup(s->data.data(), s->data.size());
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_ScriptStop(void* /*self*/, void*, void*, void*, void*, void*, void*)
{
    return kStatusOk;
}

static FlatScript* AllocFlatScript(bool movie, const void* data, int size)
{
    auto* s = new (std::nothrow) FlatScript{};
    if(!s)
        return nullptr;
    s->is_movie = movie;
    for(int i = 0; i < 32; ++i)
        s->fn[i] = &Flat_ScriptStop;
    /* Event: Play, Stop, Release — Movie: similar (+ seek unused). */
    s->fn[0] = &Flat_ScriptPlay;
    s->fn[1] = &Flat_ScriptStop;
    s->fn[2] = &Flat_ScriptRelease;
    if(movie)
    {
        /* Movie vtbl: release is often first in some SDKs; keep Play at [0] too via stop no-op.
         * ambx_shim Movie: seek/suspend… — HH only needs Play-equivalent submit on create. */
        s->fn[0] = &Flat_ScriptRelease;
        s->fn[1] = &Flat_ScriptPlay; /* play / unsuspend path */
        s->fn[2] = &Flat_ScriptStop;
    }
    if(data && size > 0 && !IsBadReadPtr(data, (std::size_t)size))
        s->data.assign((const char*)data, (std::size_t)size);
    return s;
}

/** createMovie(data,size,out) / createEvent(data,size,out) — IamBX byte scripts. */
template <bool IsMovie>
static std::uint32_t __cdecl Flat_CreateScript(void* /*self*/,
                                               void* a1,
                                               void* a2,
                                               void* a3,
                                               void* a4,
                                               void*,
                                               void*)
{
    const void* data = nullptr;
    int size = 0;
    void** out = nullptr;
    auto as_size = [](void* p) -> int {
        const auto v = (std::uintptr_t)p;
        if(v >= 8 && v <= 512u * 1024u)
            return (int)v;
        return 0;
    };
    /* Common: (data, size, out**) */
    if(a1 && as_size(a2) > 0 && a3 && !IsBadWritePtr(a3, sizeof(void*)))
    {
        data = a1;
        size = as_size(a2);
        out = (void**)a3;
    }
    else if(a2 && as_size(a3) > 0 && a1 && !IsBadWritePtr(a1, sizeof(void*)))
    {
        out = (void**)a1;
        data = a2;
        size = as_size(a3);
    }
    else if(a1 && as_size(a2) > 0 && a4 && !IsBadWritePtr(a4, sizeof(void*)))
    {
        data = a1;
        size = as_size(a2);
        out = (void**)a4;
    }
    char d[96];
    std::snprintf(d,
                  sizeof(d),
                  "%s size=%d data=%p out=%p",
                  IsMovie ? "movie" : "event",
                  size,
                  data,
                  (void*)out);
    Log(IsMovie ? "hh.createMovie" : "hh.createEvent", d);

    /* Also sniff name-style args (legacy). */
    TryPlayHhEventName(a1);
    TryPlayHhEventName(a2);
    TryPlayHhMovieName(a1);
    TryPlayHhMovieName(a2);

    if(!out)
        return kStatusOk;
    FlatScript* script = AllocFlatScript(IsMovie, data, size);
    *out = script;
    if(!script)
        return kStatusOk;
    /* createEvent: HH often Play()s immediately after; also submit now so we
     * light even if Play vtbl index differs. Movies stay suspended until Play. */
    if(!IsMovie && !script->data.empty())
    {
        if(g_hh_cinematic_sticky.load())
        {
            g_session.Clear();
            g_hh_cinematic_sticky.store(false);
            Log("hh.clear", "createEvent");
        }
        EnsureRenderThread();
        TrySubmitMarkup(script->data.data(), script->data.size());
        Log("hh.event_play", "createEvent auto");
    }
    else if(IsMovie && !script->data.empty())
    {
        /* Side-channel parity with CreateFile movie path. */
        if(g_hh_cinematic_sticky.load())
        {
            g_session.Clear();
            g_hh_cinematic_sticky.store(false);
        }
        EnsureRenderThread();
        TrySubmitMarkup(script->data.data(), script->data.size());
        g_hh_cinematic_sticky.store(true);
        Log("hh.movie_play", "createMovie auto");
    }
    return kStatusOk;
}

/**
 * EngineClient1 slot 2 — Send(self, data, len, p3, p4, p5, timeout_ms).
 * Every amBX effect a CamBXCOM client makes (lights, fans, rumble, events,
 * movies, retracts) arrives here as markup: ambxrt builds IamBX on top of this
 * one call. Philips returns OK at once for len 0 and 2002 for NULL data.
 */
static std::atomic<unsigned> g_engine_sends{0};

/** Every Send, in order, to %TEMP%\openrgb_ambx_sends_<exe>_<pid>.txt: full body the
 *  first time, "same as #k" after that. Capped at 64 MiB of bodies. */
static void DumpEngineSend(unsigned count, const void* data, std::size_t n, void* p3, void* timeout)
{
    static std::mutex mu;
    static std::vector<std::pair<std::uint64_t, unsigned>> seen;
    static std::size_t written = 0;
    static FILE* f = nullptr;
    static bool tried = false;
    if(n > 1024u * 1024u || IsBadReadPtr(data, n))
        return;
    std::uint64_t h = 1469598103934665603ull;
    const auto* c = (const unsigned char*)data;
    for(std::size_t i = 0; i < n; ++i)
        h = (h ^ c[i]) * 1099511628211ull;
    h ^= (std::uint64_t)(std::uintptr_t)p3 << 48;
    std::lock_guard<std::mutex> lk(mu);
    unsigned first = 0;
    for(const auto& e : seen)
        if(e.first == h)
            first = e.second;
    if(!first)
        seen.emplace_back(h, count);
    if(!f && !tried)
    {
        tried = true;
        char tmp[MAX_PATH]{};
        char exe[MAX_PATH]{};
        GetTempPathA(MAX_PATH, tmp);
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        const char* base = std::strrchr(exe, '\\');
        base = base ? base + 1 : exe;
        char path[MAX_PATH * 2];
        std::snprintf(path, sizeof(path), "%sopenrgb_ambx_sends_%s_%lu.txt", tmp, base, GetCurrentProcessId());
        /* Shared so the dump can be read while the game runs. */
        f = _fsopen(path, "wb", _SH_DENYNO);
        if(f)
            Log("engine.dump", path);
    }
    if(!f)
        return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::fprintf(f,
                 first ? "===== #%u %02u:%02u:%02u.%03u len=%u p3=%p t=%u same as #%u =====\n"
                       : "\n===== #%u %02u:%02u:%02u.%03u len=%u p3=%p t=%u =====\n",
                 count,
                 st.wHour,
                 st.wMinute,
                 st.wSecond,
                 st.wMilliseconds,
                 (unsigned)n,
                 p3,
                 (unsigned)(std::uintptr_t)timeout,
                 first);
    if(first || written > 64u * 1024u * 1024u)
    {
        std::fflush(f);
        return;
    }
    for(std::size_t i = 0; i < n; ++i)
    {
        const unsigned char b = c[i];
        if(b == '\n' || b == '\r' || b == '\t' || (b >= 0x20 && b < 0x7f))
            std::fputc(b, f);
        else
            std::fprintf(f, "\\x%02X", b);
    }
    std::fputc('\n', f);
    std::fflush(f);
    written += n;
}

static std::uint32_t __cdecl Flat_EngineSend(void* self, void* data, void* len, void* p3, void* p4, void* p5,
                                             void* timeout)
{
    const std::size_t n = (std::size_t)(std::uintptr_t)len;
    if(n == 0 || !data)
    {
        char d[128];
        std::snprintf(d, sizeof(d), "data=%p len=%u p3=%p p4=%p p5=%p t=%u", data, (unsigned)n, p3, p4, p5,
                      (unsigned)(std::uintptr_t)timeout);
        Log("engine.send_empty", d);
        return n == 0 ? kStatusOk : 0x7D2;
    }
    const unsigned count = ++g_engine_sends;
    /* Full detail for the first sends, then a sample — HH may stream colour. */
    {
        char head[72]{};
        if(!IsBadReadPtr(data, n < 64 ? n : 64))
        {
            const auto* c = (const unsigned char*)data;
            std::size_t k = 0;
            for(; k < n && k < 64; ++k)
                head[k] = (c[k] >= 0x20 && c[k] < 0x7f) ? (char)c[k] : '.';
            head[k] = 0;
        }
        char d[192];
        std::snprintf(d,
                      sizeof(d),
                      "#%u len=%u p3=%p p4=%p p5=%p t=%u head=%s",
                      count,
                      (unsigned)n,
                      p3,
                      p4,
                      p5,
                      (unsigned)(std::uintptr_t)timeout,
                      head);
        Log("engine.send", d);
    }
    if(n > 4u * 1024u * 1024u || IsBadReadPtr(data, n))
        return 0x7D2;
    /* No hh.clear here: HH sends retracts while Bink cinematics play, and a
     * clear on every send killed the cutscene lighting. */
    g_engine_live.store(true);
    DumpEngineSend(count, data, n, p3, timeout);
    EnsureRenderThread();
    /* Flag 1 = a movie load (Philips ambxrt IamBX_Movie: seek 0, then Send with 1).
     * It runs on the movie clock, which the game moves with [5] seek / [10][11] freeze. */
    if((std::uintptr_t)p5 == 1 && AmbxPlayer::LooksLikeMarkup(data, n))
    {
        g_session.PlayMovie((const char*)data, n, true, EngineConnOf(self));
        Log("movie.load", "flag 1: script runs on the movie clock");
        return kStatusOk;
    }
    t_send_conn = EngineConnOf(self);
    TrySubmitMarkup(data, n);
    t_send_conn = -1;
    return kStatusOk;
}

/** EngineClient1 slot 0 = Release. The connection's movie ends with it (HH
 *  retracts its cutscene first anyway, then releases that connection). */
static std::uint32_t __cdecl Flat_EngineRelease(void* self, void*, void*, void*, void*, void*, void*)
{
    const int conn = EngineConnOf(self);
    g_session.ReleaseMovieConn(conn);
    char d[32];
    std::snprintf(d, sizeof(d), "conn %d", conn);
    Log("engine.release", d);
    return kStatusOk;
}

/** EngineClient1 slot 12 (self) — Philips returns 2006 for a live engine. */
static std::uint32_t __cdecl Flat_EngineSlot12(void*, void*, void*, void*, void*, void*, void*)
{
    Log("local.call", "Engine slot[12]");
    return 0x7D6;
}

static void EnsureFlatTables()
{
    if(g_tables_ready)
        return;
    /* Philips EngineClient1 (amBX_InterfacesCOM, object+0x78), reversed from
     * the DLL and from how ambxrt drives it:
     *   [0]  Release(self)
     *   [1]  DATA — pointer to a 4-method sub-interface
     *   [2]  Send(data, len, p3, p4, p5, timeout)   ← all markup
     *   [3]  (self,a1..a4)  [4] (self,a1..a5)  [5] (self,a1..a3)
     *   [6]  (self,a1,a2)   [7] (self,a1,a2)
     *   [8]/[9] movie hold on/off (op 11)  [10]/[11] movie freeze on/off (op 12)
     *   [12] (self) → 0x7D6
     * Unknown ones log their args and return OK until a capture names them. */
    static const FlatFn kNop[16] = {&Flat_NopSlot<0>,  &Flat_NopSlot<1>,  &Flat_NopSlot<2>,  &Flat_NopSlot<3>,
                                    &Flat_NopSlot<4>,  &Flat_NopSlot<5>,  &Flat_NopSlot<6>,  &Flat_NopSlot<7>,
                                    &Flat_NopSlot<8>,  &Flat_NopSlot<9>,  &Flat_NopSlot<10>, &Flat_NopSlot<11>,
                                    &Flat_NopSlot<12>, &Flat_NopSlot<13>, &Flat_NopSlot<14>, &Flat_NopSlot<15>};
    for(int i = 0; i < 32; ++i)
    {
        const FlatFn nop = i < 16 ? kNop[i] : &Flat_NopSlot<31>;
        g_engine_table.fn[i] = nop;
        g_app_table.fn[i] = nop;
        g_core_table.fn[i] = nop;
        g_app_sub_table.fn[i] = nop;
        g_engine_sub_table.fn[i] = nop;
        /* Light/Fan/Rumble: release + getEnabled/getLocation-style queries */
        g_device_table.fn[i] = &Flat_DeviceQuery;
    }
    g_engine_table.fn[0] = &Flat_EngineRelease;
    g_engine_table.fn[1] = reinterpret_cast<FlatFn>(&g_engine_sub_table);
    g_engine_table.fn[2] = &Flat_EngineSend;
    g_engine_table.fn[5] = &Flat_EngineMovieSeek;
    g_engine_table.fn[6] = &Flat_EngineMovieTime;
    g_engine_table.fn[8] = &Flat_EngineMovieHold;
    g_engine_table.fn[9] = &Flat_EngineMovieRelease;
    g_engine_table.fn[10] = &Flat_EngineMovieFreeze;
    g_engine_table.fn[11] = &Flat_EngineMovieUnfreeze;
    g_engine_table.fn[12] = &Flat_EngineSlot12;
    g_device_table.fn[0] = &Flat_NopSlot<0>; /* release */
    /* ApplicationClient1: [0] Release, [1] DATA sub-interface, [2] ConnectEngine */
    g_app_table.fn[1] = reinterpret_cast<FlatFn>(&g_app_sub_table);
    g_app_table.fn[2] = &Flat_ConnectEngine;
    /* Core[+0x14] = index 5 → RegisterApp */
    g_core_table.fn[5] = &Flat_RegisterApp;
    g_core_table.fn[1] = &Flat_CoreVersionText;
    g_core_table.fn[2] = &Flat_CoreErrorText;
    g_tables_ready = true;
}

static void* MakeCore()
{
    EnsureFlatTables();
    return &g_core_table;
}

static void LocalTeardown()
{
    Log("local.Teardown", "");
    g_torn_down = true;
    StopAmoebaGoalMouseHook();
    StopExtHookPoller();
    StopRenderThread();
    g_session.Clear();
    /* Game released amBX: black out and end the Spatial session now, so the
     * last colours do not stay stuck until the process exits. */
    GwUdp::PushEndSession("ambx_com");
}

/* ---- Hook Zinc extension FunctionTwo (plaintext <amBX> markup) ----
 * amOEBA unpacks stock amBXLink as %TEMP%\…\*fspext.dll (unmangled exports).
 * Defender unpacks ZrtamBXLink as %TEMP%\…\0.mdd with MSVC-mangled exports
 * (`?FunctionTwo@@YAHPAD@Z`). Beside-exe amBXLink.dll is never loaded either
 * way — we are already in-process via CamBXCOM, so patch FunctionTwo's entry. */

using FnExtTwo = int(__cdecl*)(char*);
using FnExtOne = int(__cdecl*)();
using FnExtFour = const char*(__cdecl*)(); /* version / id string — stock AVs if amBXLink missing */
using FnExtSix = int(__cdecl*)(char*, float, float, float);   /* SetLight */
using FnExtSeven = int(__cdecl*)(char*, float);               /* SetFan */
using FnExtEight = int(__cdecl*)(char*, float);               /* SetFade */
using FnExtNine = int(__cdecl*)(char*, char*, float, float);  /* SetRumble */
static FnExtTwo g_ext_two_tramp = nullptr;
static FnExtOne g_ext_one_tramp = nullptr;
static FnExtFour g_ext_four_tramp = nullptr;
static FnExtSix g_ext_six_tramp = nullptr;
static FnExtSeven g_ext_seven_tramp = nullptr;
static FnExtEight g_ext_eight_tramp = nullptr;
static FnExtNine g_ext_nine_tramp = nullptr;
static std::atomic<bool> g_ext_two_hooked{false};
static std::atomic<bool> g_ext_one_hooked{false};
static std::atomic<bool> g_ext_four_hooked{false};
static std::atomic<bool> g_ext_live_hooked{false};
static std::atomic<bool> g_ext_hook_poll_stop{true};
static std::thread g_ext_hook_poll;
alignas(16) static unsigned char g_ext_two_tramp_bytes[32];
alignas(16) static unsigned char g_ext_one_tramp_bytes[32];
alignas(16) static unsigned char g_ext_four_tramp_bytes[32];
alignas(16) static unsigned char g_ext_six_tramp_bytes[32];
alignas(16) static unsigned char g_ext_seven_tramp_bytes[32];
alignas(16) static unsigned char g_ext_eight_tramp_bytes[32];
alignas(16) static unsigned char g_ext_nine_tramp_bytes[32];
/* Stock null-object path returns this exact string (RVA ~0x1D10). Returning
 * "1.0.0" / any other token makes Zinc take the "version OK" path and crash. */
static const char kExtFourSafe[] = "No amBX Version Available";
/* Prefer the copy inside the hooked fspext/.mdd so the pointer stays in-module. */
static const char* g_ext_four_mod_str = kExtFourSafe;

static void LiveSetLight(const char* loc, float r, float g, float b)
{
    g_session.LiveSetLight(loc, r, g, b);
}

static void LiveSetFan(const char* loc, float intensity)
{
    g_session.LiveSetFan(loc, intensity);
}

static void LiveSetRumble(const char* loc, const char* wave, float speed, float intensity)
{
    g_session.LiveSetRumble(loc, wave, speed, intensity);
}

static void LiveSetFade(const char* loc, float seconds)
{
    g_session.LiveSetFade(loc, seconds);
}

static bool GoalLocEq(const char* a, const char* b)
{
    return a && b && std::strncmp(a, b, 7) == 0;
}

static bool IsGoalLoc(const char* p)
{
    return GoalLocEq(p, "n ne nw") || GoalLocEq(p, "ne e se") || GoalLocEq(p, "nw w sw")
           || GoalLocEq(p, "se s sw");
}

static void PersistAmoebaGoal(const char* loc7)
{
    wchar_t local[MAX_PATH]{};
    if(GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0)
        return;
    std::wstring path = local;
    path += L"\\OpenRGB\\ambx\\amoeba_goal";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if(f == INVALID_HANDLE_VALUE)
        return;
    DWORD w = 0;
    WriteFile(f, loc7, 7, &w, nullptr);
    WriteFile(f, "\n", 1, &w, nullptr);
    CloseHandle(f);
}

static void SetAmoebaGoal(const char* loc7, const char* via)
{
    if(!IsGoalLoc(loc7))
        return;
    {
        std::lock_guard<std::mutex> lock(g_goal_mu);
        if(GoalLocEq(g_amoeba_goal, loc7) && g_goal_user.load())
            return;
        std::memcpy(g_amoeba_goal, loc7, 7);
        g_amoeba_goal[7] = 0;
    }
    g_goal_user = true;
    PersistAmoebaGoal(loc7);
    char d[64];
    std::snprintf(d, sizeof(d), "%s via %s", loc7, via ? via : "-");
    Log("amoeba.goal", d);
}

static void PollAmoebaGoalFileEnv()
{
    char env[32]{};
    if(GetEnvironmentVariableA("OPENRGB_AMBX_GOAL", env, sizeof(env)) > 0)
    {
        for(char* p = env; *p; ++p)
            *p = (char)std::tolower((unsigned char)*p);
        if(std::strcmp(env, "n") == 0 || std::strcmp(env, "north") == 0)
            SetAmoebaGoal("n ne nw", "env");
        else if(std::strcmp(env, "e") == 0 || std::strcmp(env, "east") == 0)
            SetAmoebaGoal("ne e se", "env");
        else if(std::strcmp(env, "s") == 0 || std::strcmp(env, "south") == 0)
            SetAmoebaGoal("se s sw", "env");
        else if(std::strcmp(env, "w") == 0 || std::strcmp(env, "west") == 0)
            SetAmoebaGoal("nw w sw", "env");
        else if(IsGoalLoc(env))
            SetAmoebaGoal(env, "env");
    }
    wchar_t local[MAX_PATH]{};
    if(GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0)
        return;
    std::wstring path = local;
    path += L"\\OpenRGB\\ambx\\amoeba_goal";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if(f == INVALID_HANDLE_VALUE)
        return;
    char buf[32]{};
    DWORD n = 0;
    ReadFile(f, buf, sizeof(buf) - 1, &n, nullptr);
    CloseHandle(f);
    if(n >= 7 && IsGoalLoc(buf))
        SetAmoebaGoal(buf, "file");
}

/** Stock Flash bug workaround: rewrite amoeba_goal <location> in place (all walls 7 chars). */
static void ApplyAmoebaGoalOverride(char* markup)
{
    if(!markup)
        return;
    PollAmoebaGoalFileEnv();
    char want[8];
    {
        std::lock_guard<std::mutex> lock(g_goal_mu);
        std::memcpy(want, g_amoeba_goal, 8);
    }
    /* Case-insensitive search for object name amoeba_goal, then its location. */
    for(char* p = markup; *p; ++p)
    {
        if(_strnicmp(p, "<name>amoeba_goal</name>", 23) != 0)
            continue;
        char* loc = std::strstr(p, "<location>");
        char* obj_end = std::strstr(p, "</object>");
        if(!loc || !obj_end || loc > obj_end)
            return;
        loc += 10; /* after <location> */
        char* loc_end = std::strstr(loc, "</location>");
        if(!loc_end || loc_end > obj_end)
            return;
        const std::size_t len = (std::size_t)(loc_end - loc);
        if(len == 7 && IsGoalLoc(loc))
        {
            if(!g_goal_user.load())
            {
                /* Seed from first script until the user picks a wall. */
                std::lock_guard<std::mutex> lock(g_goal_mu);
                std::memcpy(g_amoeba_goal, loc, 7);
                g_amoeba_goal[7] = 0;
                std::memcpy(want, g_amoeba_goal, 8);
            }
            if(!GoalLocEq(loc, want))
            {
                std::memcpy(loc, want, 7);
                Log("amoeba.goal", "rewrote baked location");
            }
        }
        return;
    }
}

static bool ForegroundIsAmoeba(HWND* out_hwnd, RECT* out_client)
{
    HWND w = GetForegroundWindow();
    if(!w)
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if(pid != GetCurrentProcessId())
        return false;
    wchar_t title[128]{};
    GetWindowTextW(w, title, 128);
    /* Zinc title is "amOEBA". */
    if(!title[0])
        return false;
    RECT rc{};
    if(!GetClientRect(w, &rc))
        return false;
    if(out_hwnd)
        *out_hwnd = w;
    if(out_client)
        *out_client = rc;
    return true;
}

static LRESULT CALLBACK AmoebaGoalMouseProc(int code, WPARAM wp, LPARAM lp)
{
    if(code == HC_ACTION && (wp == WM_LBUTTONDOWN || wp == WM_LBUTTONUP))
    {
        HWND hwnd = nullptr;
        RECT client{};
        if(ForegroundIsAmoeba(&hwnd, &client))
        {
            const auto* hs = reinterpret_cast<MSLLHOOKSTRUCT*>(lp);
            POINT pt = hs->pt;
            ScreenToClient(hwnd, &pt);
            const int w = client.right - client.left;
            const int h = client.bottom - client.top;
            /* Options circle ~centre; N S E W row under amBX (see options_menu_92). */
            if(w >= 400 && h >= 400)
            {
                const int cx = w / 2;
                const int cy = h / 2;
                const int row_y0 = cy - h / 12;
                const int row_y1 = cy + h / 40;
                const int row_x0 = cx - w / 5;
                const int row_x1 = cx + w / 5;
                if(pt.y >= row_y0 && pt.y <= row_y1 && pt.x >= row_x0 && pt.x <= row_x1)
                {
                    const int span = row_x1 - row_x0;
                    const int slot = span > 0 ? (pt.x - row_x0) * 4 / span : 0;
                    /* Screen order in options UI: N, S, E, W. */
                    if(slot <= 0)
                        SetAmoebaGoal("n ne nw", "click-N");
                    else if(slot == 1)
                        SetAmoebaGoal("se s sw", "click-S");
                    else if(slot == 2)
                        SetAmoebaGoal("ne e se", "click-E");
                    else
                        SetAmoebaGoal("nw w sw", "click-W");
                }
            }
        }
    }
    return CallNextHookEx(g_mouse_hook, code, wp, lp);
}

static void EnsureAmoebaGoalMouseHook()
{
    if(g_mouse_hook || g_mouse_thread.joinable())
        return;
    g_mouse_stop = false;
    g_mouse_thread = std::thread([] {
        g_mouse_tid = GetCurrentThreadId();
        g_mouse_hook = SetWindowsHookExW(WH_MOUSE_LL, AmoebaGoalMouseProc, g_module, 0);
        if(!g_mouse_hook)
        {
            Log("amoeba.goal", "mouse hook failed");
            g_mouse_tid = 0;
            return;
        }
        Log("amoeba.goal", "mouse hook on");
        MSG msg;
        while(!g_mouse_stop.load())
        {
            const BOOL ok = GetMessageW(&msg, nullptr, 0, 0);
            if(ok <= 0)
                break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if(g_mouse_hook)
        {
            UnhookWindowsHookEx(g_mouse_hook);
            g_mouse_hook = nullptr;
        }
        g_mouse_tid = 0;
    });
}

static void StopAmoebaGoalMouseHook()
{
    g_mouse_stop = true;
    const DWORD tid = g_mouse_tid.load();
    if(tid)
        PostThreadMessageW(tid, WM_QUIT, 0, 0);
    if(g_mouse_thread.joinable())
        g_mouse_thread.join();
}

/** Stock fspext FunctionTwo can AV once Philips RT is missing / our COM owns the
 *  session — keep SEH off the C++ path (no destructors in this frame). */
static int CallExtTwoStock(char* markup)
{
    if(!g_ext_two_tramp)
        return 0;
    __try
    {
        return g_ext_two_tramp(markup);
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static int __cdecl Hook_Ext_FunctionTwo(char* markup)
{
    if(markup)
    {
        /* N/S/E/W options = goal-colour wall. Disable with OPENRGB_AMBX_GOAL_HOOK=0
         * if LL hook hangs Zinc teardown on a given box. */
        char goal_hook[8]{};
        const DWORD gh = GetEnvironmentVariableA("OPENRGB_AMBX_GOAL_HOOK", goal_hook, sizeof(goal_hook));
        /* amOEBA only: Defender shares this Zinc FunctionTwo path. */
        if(HostIsAmoeba())
        {
            if(!(gh > 0 && (goal_hook[0] == '0' || goal_hook[0] == 'n' || goal_hook[0] == 'N')))
                EnsureAmoebaGoalMouseHook();
            ApplyAmoebaGoalOverride(markup);
        }
        const std::size_t n = strnlen(markup, 512u * 1024u);
        char d[96];
        std::snprintf(d, sizeof(d), "n=%u head=%.40s", (unsigned)n, markup);
        Log("ext.FunctionTwo", d);
        TrySubmitMarkup(markup, n);
        EnsureRenderThread();
    }
    /* amOEBA: our player already owns the markup — stock trampoline AVs / re-enters
     * CamBXCOM when a colour change hits and takes the process down. */
    if(HostIsAmoeba())
        return 0;
    return CallExtTwoStock(markup);
}

static int __cdecl Hook_Ext_FunctionOne()
{
    Log("ext.FunctionOne", "enter");
    int rc = g_ext_one_tramp ? g_ext_one_tramp() : 0;
    /* ZrtamBXLink FunctionOne returns 1 when the ready-flag is already set
     * (extension auto-init often runs once before Flash Setup). Defender's
     * ActionScript only enters readyToamBX when Setup == 0. */
    if(rc != 0)
    {
        char d[64];
        std::snprintf(d, sizeof(d), "leave rc=%d -> 0 (Flash Setup)", rc);
        Log("ext.FunctionOne", d);
        rc = 0;
    }
    else
    {
        Log("ext.FunctionOne", "leave rc=0");
    }
    return rc;
}

/** Stock fspext FunctionFour AVs on a bad object ptr (vcall). Never call into
 *  stock — return the same safe string the null-object path uses. */
static const char* __cdecl Hook_Ext_FunctionFour()
{
    return g_ext_four_mod_str ? g_ext_four_mod_str : kExtFourSafe;
}

static int CallExtSixStock(char* loc, float r, float g, float b)
{
    if(HostIsAmoeba() || !g_ext_six_tramp)
        return 0;
    __try
    {
        return g_ext_six_tramp(loc, r, g, b);
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static int CallExtSevenStock(char* loc, float intensity)
{
    if(HostIsAmoeba() || !g_ext_seven_tramp)
        return 0;
    __try
    {
        return g_ext_seven_tramp(loc, intensity);
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static int CallExtEightStock(char* loc, float seconds)
{
    if(HostIsAmoeba() || !g_ext_eight_tramp)
        return 0;
    __try
    {
        return g_ext_eight_tramp(loc, seconds);
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static int CallExtNineStock(char* loc, char* wave, float speed, float intensity)
{
    if(HostIsAmoeba() || !g_ext_nine_tramp)
        return 0;
    __try
    {
        return g_ext_nine_tramp(loc, wave, speed, intensity);
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static int __cdecl Hook_Ext_FunctionSix(char* loc, float r, float g, float b)
{
    char d[96];
    std::snprintf(d, sizeof(d), "%s r=%.2f g=%.2f b=%.2f", loc ? loc : "-", r, g, b);
    Log("ext.SetLight", d);
    LiveSetLight(loc, r, g, b);
    return CallExtSixStock(loc, r, g, b);
}

static int __cdecl Hook_Ext_FunctionSeven(char* loc, float intensity)
{
    char d[64];
    std::snprintf(d, sizeof(d), "%s i=%.2f", loc ? loc : "-", intensity);
    Log("ext.SetFan", d);
    LiveSetFan(loc, intensity);
    return CallExtSevenStock(loc, intensity);
}

static int __cdecl Hook_Ext_FunctionEight(char* loc, float seconds)
{
    char d[64];
    std::snprintf(d, sizeof(d), "%s t=%.2f", loc ? loc : "-", seconds);
    Log("ext.SetFade", d);
    LiveSetFade(loc, seconds);
    return CallExtEightStock(loc, seconds);
}

static int __cdecl Hook_Ext_FunctionNine(char* loc, char* wave, float speed, float intensity)
{
    char d[96];
    std::snprintf(d,
                  sizeof(d),
                  "%s wave=%s sp=%.2f i=%.2f",
                  loc ? loc : "-",
                  wave ? wave : "-",
                  speed,
                  intensity);
    Log("ext.SetRumble", d);
    LiveSetRumble(loc, wave, speed, intensity);
    return CallExtNineStock(loc, wave, speed, intensity);
}

static bool InstallJmpHook(void* target, void* detour, void* trampoline, unsigned steal)
{
    if(!target || !detour || !trampoline || steal < 5 || steal > 16)
        return false;
    auto* src = (unsigned char*)target;
    auto* tr = (unsigned char*)trampoline;
    if(src[0] == 0xE9)
        return true; /* already hooked */

    /* Known prologues only — never split a multi-byte insn. */
    const bool ok_cmp7 = (steal == 7 && src[0] == 0x80 && src[1] == 0x3D);
    const bool ok_sub6 = (steal == 6 && src[0] == 0x55 && src[1] == 0x8B && src[2] == 0xEC
                          && src[3] == 0x83 && src[4] == 0xEC); /* … sub esp,imm8 */
    const bool ok_push6 = (steal == 6 && src[0] == 0x55 && src[1] == 0x8B && src[2] == 0xEC
                           && src[3] == 0x51 && src[4] == 0x6A); /* … push ecx; push imm8 */
    /* binkw32 _BinkOpen@8: sub esp, imm32 (6 bytes). */
    const bool ok_sub_esp6 = (steal == 6 && src[0] == 0x81 && src[1] == 0xEC);
    /* mov eax, imm32; ret  — common tiny FunctionFour */
    const bool ok_mov_ret6 = (steal == 6 && src[0] == 0xB8 && src[5] == 0xC3);
    /* push ebp; mov ebp, esp; … (5-byte jmp needs ≥5; steal 5 if next is pad/nop) */
    const bool ok_frame5 = (steal == 5 && src[0] == 0x55 && src[1] == 0x8B && src[2] == 0xEC);
    /* amOEBA fspext FunctionFour: push -1; push dword ptr [abs32] (SEH) */
    const bool ok_seh8 = (steal == 8 && src[0] == 0x6A && src[1] == 0xFF && src[2] == 0xFF && src[3] == 0x35);
    if(!ok_cmp7 && !ok_sub6 && !ok_push6 && !ok_sub_esp6 && !ok_mov_ret6 && !ok_frame5 && !ok_seh8)
    {
        char d[64];
        std::snprintf(d, sizeof(d), "bad prologue %02X %02X %02X steal=%u", src[0], src[1], src[2], steal);
        Log("ext.hook", d);
        return false;
    }

    std::memcpy(tr, src, steal);
    tr[steal] = 0xE9; /* jmp rel32 back to target+steal */
    const auto back = (std::intptr_t)(src + steal) - (std::intptr_t)(tr + steal + 5);
    std::memcpy(tr + steal + 1, &back, 4);

    DWORD old = 0;
    if(!VirtualProtect(src, steal, PAGE_EXECUTE_READWRITE, &old))
        return false;
    src[0] = 0xE9;
    const auto rel = (std::intptr_t)detour - (std::intptr_t)(src + 5);
    std::memcpy(src + 1, &rel, 4);
    for(unsigned i = 5; i < steal; ++i)
        src[i] = 0x90;
    VirtualProtect(src, steal, old, &old);
    FlushInstructionCache(GetCurrentProcess(), src, steal);
    FlushInstructionCache(GetCurrentProcess(), tr, steal + 5);
    return true;
}

static void* FindExport(HMODULE mod, const char* plain, const char* mangled)
{
    if(!mod)
        return nullptr;
    /* Skip our beside-exe shim. */
    if(GetProcAddress(mod, "AmbxLink_GetVersion"))
        return nullptr;
    if(plain)
    {
        if(void* p = (void*)GetProcAddress(mod, plain))
            return p;
    }
    if(mangled)
    {
        if(void* p = (void*)GetProcAddress(mod, mangled))
            return p;
    }
    return nullptr;
}

static bool TryHookLiveApis(HMODULE mod, const wchar_t* mod_name)
{
    if(g_ext_live_hooked.load())
        return true;
    struct Item
    {
        const char* plain;
        const char* mangled;
        void* detour;
        void* tramp_bytes;
        void** tramp_fn;
        unsigned steal;
        const char* tag;
    };
    void* six = nullptr;
    void* seven = nullptr;
    void* eight = nullptr;
    void* nine = nullptr;
    Item items[] = {
        {"SetLight",
         "?FunctionSix@@YAHPADMMM@Z",
         (void*)&Hook_Ext_FunctionSix,
         g_ext_six_tramp_bytes,
         (void**)&g_ext_six_tramp,
         6,
         "SetLight"},
        {"SetFan",
         "?FunctionSeven@@YAHPADM@Z",
         (void*)&Hook_Ext_FunctionSeven,
         g_ext_seven_tramp_bytes,
         (void**)&g_ext_seven_tramp,
         6,
         "SetFan"},
        {"SetFade",
         "?FunctionEight@@YAHPADM@Z",
         (void*)&Hook_Ext_FunctionEight,
         g_ext_eight_tramp_bytes,
         (void**)&g_ext_eight_tramp,
         6,
         "SetFade"},
        {"SetRumble",
         "?FunctionNine@@YAHPAD0MM@Z",
         (void*)&Hook_Ext_FunctionNine,
         g_ext_nine_tramp_bytes,
         (void**)&g_ext_nine_tramp,
         6,
         "SetRumble"},
    };
    int ok = 0;
    for(Item& it : items)
    {
        void* p = FindExport(mod, it.plain, it.mangled);
        if(!p)
            continue;
        auto* src = (unsigned char*)p;
        if(!(src[0] == 0x55 && src[1] == 0x8B && src[2] == 0xEC && src[3] == 0x51 && src[4] == 0x6A)
           && src[0] != 0xE9)
            continue;
        if(!InstallJmpHook(p, it.detour, it.tramp_bytes, it.steal))
            continue;
        *it.tramp_fn = it.tramp_bytes;
        char d[160];
        std::snprintf(d, sizeof(d), "%s ok module=%ls addr=%p", it.tag, mod_name, p);
        Log("ext.hook", d);
        ++ok;
        if(it.detour == (void*)&Hook_Ext_FunctionSix)
            six = p;
        else if(it.detour == (void*)&Hook_Ext_FunctionSeven)
            seven = p;
        else if(it.detour == (void*)&Hook_Ext_FunctionEight)
            eight = p;
        else
            nine = p;
    }
    (void)six;
    (void)seven;
    (void)eight;
    (void)nine;
    if(ok > 0)
        g_ext_live_hooked = true;
    return g_ext_live_hooked.load();
}

static const char* FindModuleCString(HMODULE mod, const char* needle)
{
    if(!mod || !needle || !needle[0])
        return nullptr;
    auto* dos = (IMAGE_DOS_HEADER*)mod;
    if(dos->e_magic != IMAGE_DOS_SIGNATURE)
        return nullptr;
    auto* nt = (IMAGE_NT_HEADERS*)((unsigned char*)mod + dos->e_lfanew);
    if(nt->Signature != IMAGE_NT_SIGNATURE)
        return nullptr;
    const std::size_t nlen = std::strlen(needle);
    const unsigned char* base = (const unsigned char*)mod;
    const DWORD img = nt->OptionalHeader.SizeOfImage;
    if(img < nlen + 1)
        return nullptr;
    for(DWORD i = 0; i + nlen < img; ++i)
    {
        if(base[i] != (unsigned char)needle[0])
            continue;
        if(std::memcmp(base + i, needle, nlen) == 0 && base[i + nlen] == 0)
            return (const char*)(base + i);
    }
    return nullptr;
}

static bool TryHookFspextFunctionFour(HMODULE mod, const wchar_t* mod_name)
{
    if(g_ext_four_hooked.load())
        return true;
    /* Only amOEBA's stock fspext needs the safe-null stub; other hosts keep stock. */
    if(!HostIsAmoeba())
        return false;
    void* p = FindExport(mod, "FunctionFour", "?FunctionFour@@YAPBDXZ");
    if(!p)
        p = FindExport(mod, "FunctionFour", nullptr);
    if(!p)
        return false;
    auto* src = (unsigned char*)p;
    unsigned steal = 0;
    if(src[0] == 0x6A && src[1] == 0xFF && src[2] == 0xFF && src[3] == 0x35)
        steal = 8; /* push -1; push [abs] — amOEBA stock FunctionFour */
    else if(src[0] == 0xB8 && src[5] == 0xC3)
        steal = 6;
    else if(src[0] == 0x55 && src[1] == 0x8B && src[2] == 0xEC && src[3] == 0x83 && src[4] == 0xEC)
        steal = 6;
    else if(src[0] == 0x55 && src[1] == 0x8B && src[2] == 0xEC && src[3] == 0x51 && src[4] == 0x6A)
        steal = 6;
    else if(src[0] == 0x55 && src[1] == 0x8B && src[2] == 0xEC)
        steal = 5;
    if(steal == 0)
    {
        char d[80];
        std::snprintf(d, sizeof(d), "FunctionFour prologue %02X %02X %02X %02X %02X", src[0], src[1],
                      src[2], src[3], src[4]);
        Log("ext.hook", d);
        return false;
    }
    if(!InstallJmpHook(p, (void*)&Hook_Ext_FunctionFour, g_ext_four_tramp_bytes, steal))
        return false;
    if(const char* in_mod = FindModuleCString(mod, kExtFourSafe))
        g_ext_four_mod_str = in_mod;
    else
        g_ext_four_mod_str = kExtFourSafe;
    g_ext_four_tramp = (FnExtFour)(void*)g_ext_four_tramp_bytes;
    g_ext_four_hooked = true;
    char d[160];
    std::snprintf(d, sizeof(d), "FunctionFour ok module=%ls addr=%p safe=%p", mod_name, p,
                  (const void*)g_ext_four_mod_str);
    Log("ext.hook", d);
    return true;
}

static bool TryHookFspextFunctionTwo()
{
    const bool need_two = !g_ext_two_hooked.load();
    const bool need_one = !g_ext_one_hooked.load();
    const bool need_four = !g_ext_four_hooked.load();
    const bool need_live = !g_ext_live_hooked.load();
    if(!need_two && !need_one && !need_four && !need_live)
        return true;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if(snap == INVALID_HANDLE_VALUE)
        return false;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if(Module32FirstW(snap, &me))
    {
        do
        {
            if(need_four && !g_ext_four_hooked.load())
                TryHookFspextFunctionFour(me.hModule, me.szModule);
            if(need_two && !g_ext_two_hooked.load())
            {
                void* p = FindExport(me.hModule, "FunctionTwo", "?FunctionTwo@@YAHPAD@Z");
                if(p
                   && InstallJmpHook(p, (void*)&Hook_Ext_FunctionTwo, g_ext_two_tramp_bytes, 7))
                {
                    g_ext_two_tramp = (FnExtTwo)(void*)g_ext_two_tramp_bytes;
                    g_ext_two_hooked = true;
                    char d[160];
                    std::snprintf(d, sizeof(d), "FunctionTwo ok module=%ls addr=%p", me.szModule, p);
                    Log("ext.hook", d);
                    if(!g_probe_done.exchange(true))
                        SelfTestDefenderMarkup();
                }
            }
            if(need_one && !g_ext_one_hooked.load())
            {
                void* p = FindExport(me.hModule, "FunctionOne", "?FunctionOne@@YAHXZ");
                if(p)
                {
                    auto* src = (unsigned char*)p;
                    /* Defender: push ebp; mov ebp,esp; sub esp,54h (6 bytes).
                     * amOEBA fspext FunctionOne may differ — only hook known frame. */
                    if(src[0] == 0x55 && src[1] == 0x8B && src[2] == 0xEC && src[3] == 0x83 && src[4] == 0xEC
                       && InstallJmpHook(p, (void*)&Hook_Ext_FunctionOne, g_ext_one_tramp_bytes, 6))
                    {
                        g_ext_one_tramp = (FnExtOne)(void*)g_ext_one_tramp_bytes;
                        g_ext_one_hooked = true;
                        char d[160];
                        std::snprintf(d, sizeof(d), "FunctionOne ok module=%ls addr=%p", me.szModule, p);
                        Log("ext.hook", d);
                    }
                }
            }
            if(need_live && !g_ext_live_hooked.load())
                TryHookLiveApis(me.hModule, me.szModule);
            if(g_ext_two_hooked.load() && g_ext_one_hooked.load() && g_ext_four_hooked.load()
               && g_ext_live_hooked.load())
                break;
        } while(Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    if(!g_ext_two_hooked.load())
        Log("ext.hook", "no FunctionTwo module yet");
    return g_ext_two_hooked.load();
}

static void ForceZrtReadyFlag()
{
    /* Defender ZrtamBXLink only. amOEBA fspext shares a similar cmp prologue;
     * writing the flag during early FunctionTwo install strands startup. */
    if(!HostIsDefender())
        return;
    if(!g_ext_two_hooked.load())
        return;
    auto* tr = g_ext_two_tramp_bytes;
    if(!(tr[0] == 0x80 && tr[1] == 0x3D && tr[6] == 0x01))
        return;
    std::uint32_t addr = 0;
    std::memcpy(&addr, tr + 2, 4);
    if(!addr || IsBadWritePtr((void*)(std::uintptr_t)addr, 1))
        return;
    *(volatile unsigned char*)(std::uintptr_t)addr = 1;
    char d[48];
    std::snprintf(d, sizeof(d), "ready-flag set @%08X", addr);
    Log("ext.hook", d);
}

static void SelfTestDefenderMarkup()
{
    ForceZrtReadyFlag();
    char probe_env[8]{};
    if(GetEnvironmentVariableA("OPENRGB_AMBX_PROBE", probe_env, sizeof(probe_env)) == 0
       || (probe_env[0] != '1' && probe_env[0] != 'y' && probe_env[0] != 'Y'))
        return;
    static const char kProbe[] =
        "<amBX><version>1.0.0</version><media><name>OpenRGB_Probe</name><fragment>"
        "<name>f</name><asset><name>a</name><state>a</state><type>amBX_rgb_light</type>"
        "<value>255 40 0</value><shareable>yes</shareable></asset></fragment></media>"
        "<experience><name>OpenRGB_Probe</name><fragment><object><name>o</name>"
        "<start_time>+00:00:00.00</start_time><end_time>+00:00:02.00</end_time>"
        "<importance>medium</importance><state>a</state><location>everywhere</location>"
        "</object></fragment><level>normal</level><exclusive>no</exclusive></experience></amBX>";
    Log("ext.probe", "submit Defender probe markup");
    TrySubmitMarkup(kProbe, sizeof(kProbe) - 1);
    EnsureRenderThread();
    if(g_ext_two_tramp)
    {
        const int rc = g_ext_two_tramp((char*)kProbe);
        char d[32];
        std::snprintf(d, sizeof(d), "FunctionTwo rc=%d", rc);
        Log("ext.probe", d);
    }
}

static void ExtHookPollMain()
{
    Log("ext.poll", "start");
    for(int i = 0; i < 120 && !g_ext_hook_poll_stop.load(); ++i)
    {
        TryHookFspextFunctionTwo();
        if(g_ext_two_hooked.load() && !g_probe_done.load())
        {
            SelfTestDefenderMarkup();
            g_probe_done = true;
        }
        if(g_ext_two_hooked.load() && g_probe_done.load())
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    Log("ext.poll", g_probe_done.load() ? "done probed" : "done no-probe");
}

static void EnsureExtHookPoller()
{
    if(g_ext_hook_poll.joinable())
        return;
    Log("ext.poll", "spawn");
    g_ext_hook_poll_stop = false;
    try
    {
        g_ext_hook_poll = std::thread(ExtHookPollMain);
    }
    catch(...)
    {
        Log("ext.poll", "thread spawn failed");
    }
}

static void StopExtHookPoller()
{
    g_ext_hook_poll_stop = true;
    if(g_ext_hook_poll.joinable())
        g_ext_hook_poll.join();
}

/* ---- IamBXCOM object ---- */

struct CamBXCOM;

struct IamBXCOMVtbl
{
    HRESULT(STDMETHODCALLTYPE* QueryInterface)(CamBXCOM*, REFIID, void**);
    ULONG(STDMETHODCALLTYPE* AddRef)(CamBXCOM*);
    ULONG(STDMETHODCALLTYPE* Release)(CamBXCOM*);
    HRESULT(STDMETHODCALLTYPE* GetTypeInfoCount)(CamBXCOM*, UINT*);
    HRESULT(STDMETHODCALLTYPE* GetTypeInfo)(CamBXCOM*, UINT, LCID, ITypeInfo**);
    HRESULT(STDMETHODCALLTYPE* GetIDsOfNames)(CamBXCOM*, REFIID, LPOLESTR*, UINT, LCID, DISPID*);
    HRESULT(STDMETHODCALLTYPE* Invoke)(CamBXCOM*, DISPID, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*,
                                       EXCEPINFO*, UINT*);
    HRESULT(STDMETHODCALLTYPE* amBX_EntryPoint)(CamBXCOM*, ULONG, ULONG*, void*, void*);
};

struct CamBXCOM
{
    IamBXCOMVtbl* vtbl;
    long refs;
    IUnknown* philips; /* proxy only */
};

static HRESULT STDMETHODCALLTYPE Com_QI(CamBXCOM* self, REFIID riid, void** ppv)
{
    if(!ppv)
        return E_POINTER;
    if(riid == IID_IUnknown || riid == IID_IDispatch || riid == IID_IamBXCOM)
    {
        *ppv = self;
        InterlockedIncrement(&self->refs);
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Com_AddRef(CamBXCOM* self)
{
    return (ULONG)InterlockedIncrement(&self->refs);
}

static ULONG STDMETHODCALLTYPE Com_Release(CamBXCOM* self)
{
    long n = InterlockedDecrement(&self->refs);
    if(n == 0)
    {
        if(self->philips)
            self->philips->Release();
        delete self;
        if(g_locks.load() == 0 && g_mode == Mode::Local)
        {
            StopExtHookPoller();
            StopRenderThread();
        }
    }
    return (ULONG)n;
}

static HRESULT STDMETHODCALLTYPE Com_GetTypeInfoCount(CamBXCOM*, UINT* pct)
{
    if(pct)
        *pct = 0;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Com_GetTypeInfo(CamBXCOM*, UINT, LCID, ITypeInfo** ppt)
{
    if(ppt)
        *ppt = nullptr;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE Com_GetIDsOfNames(CamBXCOM*, REFIID, LPOLESTR*, UINT, LCID, DISPID*)
{
    return DISP_E_UNKNOWNNAME;
}

static HRESULT STDMETHODCALLTYPE Com_Invoke(CamBXCOM*, DISPID, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*,
                                            EXCEPINFO*, UINT*)
{
    return DISP_E_MEMBERNOTFOUND;
}

#pragma pack(push, 4)
struct EntryOut
{
    std::uint32_t status;
    void* pCore;
    void* pfnTeardown;
};
#pragma pack(pop)

static HRESULT STDMETHODCALLTYPE Com_EntryPoint(CamBXCOM* self, ULONG uVersion, ULONG* puActual,
                                                void* pvIn, void* pvOut)
{
    char d[128];
    std::snprintf(d,
                  sizeof(d),
                  "ver=0x%08lX in=%p out=%p mode=%s",
                  (unsigned long)uVersion,
                  pvIn,
                  pvOut,
                  g_mode == Mode::Local ? "local" : "proxy");
    Log("amBX_EntryPoint", d);

    if(puActual)
        *puActual = kActualVersion;

    if(!pvOut)
        return E_POINTER;

    auto* out = (EntryOut*)pvOut;
    out->status = 0;
    out->pCore = nullptr;
    out->pfnTeardown = nullptr;

    if((uVersion & 0xFFFF0000u) != 0x01010000u)
    {
        out->status = 0x7D9;
        return S_OK;
    }

    if(g_mode == Mode::Local)
    {
        out->status = kStatusOk;
        out->pCore = MakeCore();
        out->pfnTeardown = (void*)&LocalTeardown;
        EnsureRenderThread();
        if(AllowExtHooks())
        {
            TryHookFspextFunctionTwo();
            EnsureExtHookPoller();
        }
        return S_OK;
    }

    /* Proxy: call through Philips IamBXCOM. */
    if(!self->philips)
    {
        out->status = 0x7DB;
        return S_OK;
    }
    auto** vtbl = *(void***)self->philips;
    using Ep = HRESULT(STDMETHODCALLTYPE*)(void*, ULONG, ULONG*, void*, void*);
    auto ep = (Ep)vtbl[7];
    HRESULT hr = ep(self->philips, uVersion, puActual, pvIn, pvOut);
    if(SUCCEEDED(hr) && out->pCore)
    {
        out->pCore = WrapCore((FlatFn*)out->pCore);
        Log("amBX_EntryPoint", "proxy ok — Core wrapped");
        if(AllowExtHooks())
        {
            TryHookFspextFunctionTwo();
            EnsureExtHookPoller();
        }
        EnsureRenderThread();
    }
    return hr;
}

static IamBXCOMVtbl g_com_vtbl = {Com_QI,           Com_AddRef,        Com_Release,     Com_GetTypeInfoCount,
                                  Com_GetTypeInfo,  Com_GetIDsOfNames, Com_Invoke,      Com_EntryPoint};

static CamBXCOM* CreateCamBXCOM()
{
    auto* o = new (std::nothrow) CamBXCOM{};
    if(!o)
        return nullptr;
    o->vtbl = &g_com_vtbl;
    o->refs = 1;
    o->philips = nullptr;
    if(g_mode == Mode::Proxy && EnsurePhilipsLoaded())
    {
        IClassFactory* cf = nullptr;
        HRESULT hr = g_philips_gco(CLSID_CamBXCOM, IID_IClassFactory, (void**)&cf);
        if(SUCCEEDED(hr) && cf)
        {
            IUnknown* unk = nullptr;
            hr = cf->CreateInstance(nullptr, IID_IamBXCOM, (void**)&unk);
            if(FAILED(hr))
                hr = cf->CreateInstance(nullptr, IID_IUnknown, (void**)&unk);
            cf->Release();
            if(SUCCEEDED(hr) && unk)
                o->philips = unk;
        }
        if(!o->philips)
            Log("ambx_com", "failed to create philips CamBXCOM — EntryPoint will return NOT_INSTALLED");
    }
    return o;
}

/* ---- Class factory ---- */

struct Factory;

struct FactoryVtbl
{
    HRESULT(STDMETHODCALLTYPE* QueryInterface)(Factory*, REFIID, void**);
    ULONG(STDMETHODCALLTYPE* AddRef)(Factory*);
    ULONG(STDMETHODCALLTYPE* Release)(Factory*);
    HRESULT(STDMETHODCALLTYPE* CreateInstance)(Factory*, IUnknown*, REFIID, void**);
    HRESULT(STDMETHODCALLTYPE* LockServer)(Factory*, BOOL);
};

struct Factory
{
    FactoryVtbl* vtbl;
    long refs;
};

static HRESULT STDMETHODCALLTYPE Fac_QI(Factory* self, REFIID riid, void** ppv)
{
    if(!ppv)
        return E_POINTER;
    if(riid == IID_IUnknown || riid == IID_IClassFactory)
    {
        *ppv = self;
        InterlockedIncrement(&self->refs);
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Fac_AddRef(Factory* self)
{
    return (ULONG)InterlockedIncrement(&self->refs);
}

static ULONG STDMETHODCALLTYPE Fac_Release(Factory* self)
{
    long n = InterlockedDecrement(&self->refs);
    if(n == 0)
        delete self;
    return (ULONG)n;
}

static HRESULT STDMETHODCALLTYPE Fac_CreateInstance(Factory*, IUnknown* outer, REFIID riid, void** ppv)
{
    if(outer)
        return CLASS_E_NOAGGREGATION;
    if(!ppv)
        return E_POINTER;
    CamBXCOM* obj = CreateCamBXCOM();
    if(!obj)
        return E_OUTOFMEMORY;
    HRESULT hr = Com_QI(obj, riid, ppv);
    Com_Release(obj);
    return hr;
}

static HRESULT STDMETHODCALLTYPE Fac_LockServer(Factory*, BOOL lock)
{
    if(lock)
        g_locks.fetch_add(1);
    else
        g_locks.fetch_sub(1);
    return S_OK;
}

static FactoryVtbl g_fac_vtbl = {Fac_QI, Fac_AddRef, Fac_Release, Fac_CreateInstance, Fac_LockServer};

static HRESULT RegisterClsid(bool uninstall)
{
    const wchar_t* sub = L"Software\\Classes\\CLSID\\{8C779023-BD0E-43A0-A876-C4A54E0A7D5C}\\InprocServer32";
    if(uninstall)
    {
        /* Prefer WOW6432Node path on 64-bit OS when writing from 32-bit DLL — redirected. */
        RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"Software\\Classes\\CLSID\\{8C779023-BD0E-43A0-A876-C4A54E0A7D5C}");
        return S_OK;
    }
    wchar_t path[MAX_PATH]{};
    if(!GetModuleFileNameW(g_module, path, MAX_PATH))
        return E_FAIL;
    HKEY key = nullptr;
    LONG err = RegCreateKeyExW(HKEY_LOCAL_MACHINE, sub, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr);
    if(err != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(err);
    RegSetValueExW(key, nullptr, 0, REG_SZ, (const BYTE*)path, (DWORD)((wcslen(path) + 1) * sizeof(wchar_t)));
    const wchar_t* model = L"Apartment";
    RegSetValueExW(key, L"ThreadingModel", 0, REG_SZ, (const BYTE*)model,
                   (DWORD)((wcslen(model) + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return S_OK;
}

/* Crash catcher: one minidump to %TEMP% when a fault lands in this DLL or the
 * CRT it uses (games like RD3 refuse to run under a debugger). Behaviour is
 * unchanged — the exception carries on to the game's own handlers. */
using FnMiniDumpWriteDump = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, int, void*, void*, void*);
static FnMiniDumpWriteDump g_write_dump = nullptr;
static std::atomic<bool> g_dump_written{false};

static bool AddrInModule(const void* addr, HMODULE mod)
{
    if(!mod)
        return false;
    MEMORY_BASIC_INFORMATION mbi{};
    return VirtualQuery(addr, &mbi, sizeof(mbi)) && (HMODULE)mbi.AllocationBase == mod;
}

static LONG CALLBACK CrashDumpVeh(EXCEPTION_POINTERS* ep)
{
    if(!ep || !ep->ExceptionRecord || !g_write_dump)
        return EXCEPTION_CONTINUE_SEARCH;
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    if(code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION &&
       code != EXCEPTION_INT_DIVIDE_BY_ZERO)
        return EXCEPTION_CONTINUE_SEARCH;
    const void* at = ep->ExceptionRecord->ExceptionAddress;
    if(!AddrInModule(at, g_module) && !AddrInModule(at, GetModuleHandleA("ucrtbase.dll")) &&
       !AddrInModule(at, GetModuleHandleA("msvcp140.dll")) && !AddrInModule(at, GetModuleHandleA("vcruntime140.dll")))
        return EXCEPTION_CONTINUE_SEARCH;
    if(g_dump_written.exchange(true))
        return EXCEPTION_CONTINUE_SEARCH;
    char exe[MAX_PATH]{};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    const char* base = std::strrchr(exe, '\\');
    base = base ? base + 1 : exe;
    char path[MAX_PATH]{};
    char tmp[MAX_PATH]{};
    GetTempPathA(MAX_PATH, tmp);
    std::snprintf(path, sizeof(path), "%sopenrgb_ambx_crash_%s_%lu.dmp", tmp, base, GetCurrentProcessId());
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if(f == INVALID_HANDLE_VALUE)
        return EXCEPTION_CONTINUE_SEARCH;
    struct
    {
        DWORD thread;
        EXCEPTION_POINTERS* ptrs;
        BOOL client;
    } info{GetCurrentThreadId(), ep, FALSE};
    /* MiniDumpWithIndirectlyReferencedMemory (0x40) | MiniDumpWithDataSegs (0x1). */
    g_write_dump(GetCurrentProcess(), GetCurrentProcessId(), f, 0x41, &info, nullptr, nullptr);
    CloseHandle(f);
    return EXCEPTION_CONTINUE_SEARCH;
}

static void InstallCrashDump()
{
    static std::once_flag once;
    std::call_once(once, [] {
        if(HMODULE dbghelp = LoadLibraryA("dbghelp.dll"))
            g_write_dump = (FnMiniDumpWriteDump)GetProcAddress(dbghelp, "MiniDumpWriteDump");
        if(g_write_dump)
            AddVectoredExceptionHandler(1, &CrashDumpVeh);
    });
}

} // namespace

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID)
{
    if(reason == DLL_PROCESS_ATTACH)
    {
        g_module = mod;
        DisableThreadLibraryCalls(mod);
#ifdef AMBX_PROXY_DLL
        AmbxProxyAttach(mod); /* before ReadMode: sets the launcher's defaults */
#endif
        /* No file I/O / mutex / threads under loader lock — mode only. */
        g_mode = ReadMode();
    }
    else if(reason == DLL_PROCESS_DETACH)
    {
        StopAmoebaGoalMouseHook();
        StopExtHookPoller();
        StopRenderThread();
        GwUdp::PushEndSession("ambx_com");
        GwCapture::EndSession();
        if(g_philips)
        {
            FreeLibrary(g_philips);
            g_philips = nullptr;
            g_philips_gco = nullptr;
        }
    }
    return TRUE;
}

extern "C" HRESULT STDAPICALLTYPE DllCanUnloadNow()
{
    return g_locks.load() == 0 ? S_OK : S_FALSE;
}

extern "C" HRESULT STDAPICALLTYPE DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv)
{
    if(clsid != CLSID_CamBXCOM)
        return CLASS_E_CLASSNOTAVAILABLE;
    /* Earliest safe point (not DllMain) to start the HH trace hooks. */
    InstallCrashDump();
    TryHookHostTrace();
    auto* f = new (std::nothrow) Factory{};
    if(!f)
        return E_OUTOFMEMORY;
    f->vtbl = &g_fac_vtbl;
    f->refs = 1;
    HRESULT hr = Fac_QI(f, riid, ppv);
    Fac_Release(f);
    return hr;
}

extern "C" HRESULT STDAPICALLTYPE DllRegisterServer()
{
    return RegisterClsid(false);
}

extern "C" HRESULT STDAPICALLTYPE DllUnregisterServer()
{
    return RegisterClsid(true);
}
