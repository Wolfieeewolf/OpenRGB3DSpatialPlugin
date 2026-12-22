// SPDX-License-Identifier: GPL-2.0-or-later
// CamBXCOM replacement: our player → GW01. Philips amBX is never loaded.
//
// CLSID {8C779023-BD0E-43A0-A876-C4A54E0A7D5C}  IamBXCOM {2FEBF6A6-9B56-488B-8D2A-35848DD4AC92}

#ifndef NOMINMAX
#define NOMINMAX
#endif
/* ambx_proxy.cpp catches the game's amBX request and calls this for our own object. */
#define DllGetClassObject AmbxCom_DllGetClassObject
#include <windows.h>
void AmbxProxyAttach(HMODULE mod);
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

static HMODULE g_module = nullptr;
static std::atomic<long> g_locks{0};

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

/* Dev copy only. Starts the log on first use: never open files / take locks from DllMain. */
#define LOG(...) (GW_CAPTURE(BeginSession()), GW_LOG(__VA_ARGS__))

static void EnsureRenderThread()
{
    /* Fades run at the game's own times, as Philips' engine runs them.
     * OPENRGB_AMBX_FAST=1 cuts fades under 0.5 s to 0.06 s (snappier, not 1:1). */
    static std::once_flag s_fast;
    std::call_once(s_fast, [] {
        char env[8]{};
        const bool on = GW_DEV_ENV("OPENRGB_AMBX_FAST", env, sizeof(env)) > 0
                        && (env[0] == '1' || env[0] == 'y' || env[0] == 'Y');
        if(on)
            AmbxPlayer::SetQuickFades(0.5, 0.06);
        LOG("player.quick_fades", "%s", on ? "below=0.5 cap=0.06" : "off");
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
static void ForceZrtReadyFlag();
static void StopAmoebaGoalMouseHook();
static std::atomic<bool> g_ready_done{false};
static bool InstallJmpHook(void* target, void* detour, void* trampoline, unsigned steal);
static void TryHookBinkOpen();
static void TryHookHostCreateFile();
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
        LOG("EngineClient.path_miss", "%s", file.c_str());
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
    LOG("EngineClient.path", "%s", file.c_str());
    TrySubmitMarkup(raw.data(), raw.size());
}

/* Brothers in Arms: Hell's Highway sends every effect through our engine. All we add is
 * its preload file: the states its scripts refer to. */
static std::atomic<bool> g_hh_bootstrapped{false};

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

static void TryHhBootstrap(const char* app_name)
{
    if(!HostIsBiahh())
        return;
    if(g_hh_bootstrapped.exchange(true))
        return;
    std::string ambience;
    if(!HhResolveAmbienceDir(ambience))
    {
        LOG("hh.bootstrap", "Ambience dir not found");
        g_hh_bootstrapped = false;
        return;
    }
    LOG("hh.bootstrap", "app=%s ambience=%s", app_name ? app_name : "-", ambience.c_str());

    std::string raw;
    const std::string preload = ambience + "\\Preload\\PreloadMedia.amBX";
    if(HhReadFile(preload, raw))
    {
        LOG("hh.preload", "%s", preload.c_str());
        EnsureRenderThread();
        TrySubmitMarkup(raw.data(), raw.size());
    }
    else
        LOG("hh.preload", "PreloadMedia.amBX missing");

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
    LOG("rd3.clear_menu", "%s", d.c_str());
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
            LOG("rd3.play_miss", "%s", key.c_str());
            return;
        }
        LOG("rd3.play", "%s", matched.c_str());
        EnsureRenderThread();
        /* Exclusive forever menu.ambx blocks every later experience + live setCol. */
        if(base != "menu")
        {
            Rd3DropStickyMenu(matched.c_str());
            if(as_movie && AmbxPlayer::LooksLikeMarkup(markup.data(), markup.size()))
            {
                /* A video's script: own clock, kept in step by Engine slots 5/6. */
                g_session.PlayMovie(markup.data(), markup.size());
                LOG("rd3.movie", "%s", matched.c_str());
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
        LOG("rd3.bootstrap", "ambience.jpk not found");
        g_rd3_bootstrapped = false;
        return;
    }
    std::vector<std::uint8_t> file;
    std::vector<AmbxJpak::Entry> entries;
    std::string err;
    if(!AmbxJpak::LoadFile(path.c_str(), file, entries, &err))
    {
        LOG("rd3.bootstrap", "parse fail path=%s err=%s", path.c_str(), err.empty() ? "-" : err.c_str());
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
    LOG("rd3.bootstrap", "app=%s jpak=%s entries=%u ambx=%u", app_name ? app_name : "-", path.c_str(),
        (unsigned)g_rd3_entries.size(), n_ambx);

    /* Menu ambience = safe smoke (same role as HH PreloadMedia).
     * Opt out with OPENRGB_AMBX_RD3_PRELOAD=0 — exclusive forever menu otherwise
     * sticks through races until seq/Bink/setCol clears it. */
    char preload_env[8]{};
    const DWORD penv = GW_DEV_ENV("OPENRGB_AMBX_RD3_PRELOAD", preload_env, sizeof(preload_env));
    const bool want_preload = !(penv > 0 && (preload_env[0] == '0'));
    if(want_preload)
    {
        std::string markup;
        std::string matched;
        if(AmbxJpak::FindAmbx(g_rd3_entries, g_rd3_jpak, "menu", markup, &matched) && !markup.empty())
        {
            LOG("rd3.preload", "%s", matched.c_str());
            EnsureRenderThread();
            Rd3SubmitMenu(markup);
        }
        else
            LOG("rd3.preload", "menu.ambx missing");
    }
    else
        LOG("rd3.preload", "skipped (OPENRGB_AMBX_RD3_PRELOAD=0)");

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
            LOG("rd3.bink_skip", "%s", base);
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
        LOG("rd3.bink", "%s", key.c_str());
        g_session.StopMovie(); /* a new video: the last one's movie is over */
        TryPlayRd3ScriptName(key.c_str(), true);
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

using FnBinkOpen = void*(__stdcall*)(const char* name, unsigned flags);
static FnBinkOpen g_bink_open_tramp = nullptr;
static unsigned char g_bink_tramp_bytes[32]{};
static std::atomic<bool> g_bink_hooked{false};

using FnCreateFileW = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static FnCreateFileW g_create_file_w = nullptr;
static std::atomic<bool> g_create_file_hooked{false};

static void* __stdcall Hook_BinkOpen(const char* name, unsigned flags)
{
    /* BINKFILEHANDLE: the first argument is an open Win32 file handle, not a
     * path (RD3 opens its movies this way). Reading it as a string crashed RD3. */
    constexpr unsigned kBinkFileHandle = 0x00800000u;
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
    LOG("rd3.bink_enter", "%s flags=%08X", movie ? movie : "(no name)", flags);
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
        TryBinkNameW(name);
    return g_create_file_w ? g_create_file_w(name, access, share, sa, disp, flags, template_file) : INVALID_HANDLE_VALUE;
}

static void TryHookHostCreateFile()
{
    if(!HostIsRd3())
        return;
    HMODULE host = GetModuleHandleW(nullptr);
    if(!g_create_file_hooked.load())
    {
        void* prev = PatchHostIat(host, "kernel32", "CreateFileW", (void*)&Hook_CreateFileW);
        if(!prev)
            prev = PatchHostIat(host, "api-ms-win-core-file", "CreateFileW", (void*)&Hook_CreateFileW);
        if(!prev)
            LOG("gw.createfile_hook", "IAT CreateFileW missing");
        else
        {
            g_create_file_w = (FnCreateFileW)prev;
            g_create_file_hooked.store(true);
            LOG("gw.createfile_hook", "CreateFileW IAT (RD3)");
        }
    }
}

static void TryHookBinkOpen()
{
    if(!HostIsRd3())
        return;
    if(g_bink_hooked.load())
        return;
    HMODULE bink = GetModuleHandleA("binkw32.dll");
    if(!bink)
        bink = LoadLibraryA("binkw32.dll");
    if(!bink)
    {
        LOG("rd3.bink_hook", "binkw32.dll not loaded");
        return;
    }
    void* p = (void*)GetProcAddress(bink, "_BinkOpen@8");
    if(!p)
        p = (void*)GetProcAddress(bink, "BinkOpen");
    if(!p)
    {
        LOG("rd3.bink_hook", "BinkOpen export missing");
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
        LOG("rd3.bink_hook", "BinkOpen IAT patched");
        return;
    }
    if(!InstallJmpHook(p, (void*)&Hook_BinkOpen, g_bink_tramp_bytes, 6))
    {
        LOG("rd3.bink_hook", "InstallJmpHook failed");
        return;
    }
    g_bink_open_tramp = (FnBinkOpen)(void*)g_bink_tramp_bytes;
    g_bink_hooked.store(true);
    LOG("rd3.bink_hook", "BinkOpen export JMP hooked");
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
        LOG("EngineClient.viewer_xor", "amBX key ok");
    }
    else if(!AmbxPlayer::LooksLikeMarkup(bytes, n))
    {
        /* Short event names / binary args — never HH-decode outside biahh. */
        if(!HostIsBiahh())
            return;
        std::string err;
        if(!AmbxHh::TryDecodeToMarkup(bytes, n, decoded, &err) || decoded.empty())
        {
            LOG("EngineClient.undecoded", "skip n=%u head=%02X%02X%02X%02X scrambled=%d err=%s", (unsigned)n,
                bytes[0], bytes[1], bytes[2], bytes[3], AmbxHh::LooksScrambled(bytes, n) ? 1 : 0,
                err.empty() ? "-" : err.c_str());
            return;
        }
        submit_ptr = decoded.data();
        submit_n = decoded.size();
        LOG("EngineClient.hh_decode", "%s", err.empty() ? "ok" : err.c_str());
    }
    const AmbxPlayer::SubmitResult r = g_session.Submit(submit_ptr, submit_n, t_send_conn);
    LOG("EngineClient.markup", "markup ok=%d objs=%d exp=%s", r.ok ? 1 : 0, r.objects,
        r.experiences.empty() ? "-" : r.experiences.front().c_str());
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
        LOG("viewer.chapter1", "no CONTENT/CHAPTER1.AMBX resource");
        g_viewer_chapter_loaded = false;
        return;
    }
    const DWORD sz = SizeofResource(host, hrs);
    HGLOBAL hg = LoadResource(host, hrs);
    const void* data = hg ? LockResource(hg) : nullptr;
    if(!data || sz < 16)
    {
        LOG("viewer.chapter1", "resource empty");
        g_viewer_chapter_loaded = false;
        return;
    }
    std::string decoded;
    if(!AmbxXor::DecodeToMarkup(data, (std::size_t)sz, decoded))
    {
        LOG("viewer.chapter1", "XOR decode failed");
        g_viewer_chapter_loaded = false;
        return;
    }
    const AmbxPlayer::SubmitResult r = g_session.Submit(decoded.data(), decoded.size());
    LOG("viewer.chapter1", "n=%lu ok=%d objs=%d exp=%s", (unsigned long)sz, r.ok ? 1 : 0, r.objects,
        r.experiences.empty() ? "-" : r.experiences.front().c_str());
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
/* App[1] / Engine[1] hold a pointer to a small sub-interface object (Philips
 * ctor 0x10026b70, 4 methods) — data, not a function. */
static FlatIface g_app_sub_table{};
static FlatIface g_engine_sub_table{};
static bool g_tables_ready = false;

template <int Slot>
static std::uint32_t __cdecl Flat_NopSlot(void* self, void* a1, void* a2, void* a3, void* a4, void* a5, void* a6)
{
    /* OneShotMediaPlayer may pass script bytes + length (a2); CHAPTER1.AMBX has
     * embedded NULs so strnlen-based probing alone misses it. */
    auto hint_from = [](void* maybe) -> std::size_t {
        const auto v = (std::uintptr_t)maybe;
        if(v >= 8 && v <= 512u * 1024u)
            return (std::size_t)v;
        return 0;
    };
#ifdef GW_DEV_LOG
    const char* tag = "flat";
    if(IsEngineSelf(self))
        tag = "Engine";
    else if(self == &g_app_table)
        tag = "App";
    else if(self == &g_core_table)
        tag = "Core";
    else if(self == &g_app_sub_table)
        tag = "AppSub";
    else if(self == &g_engine_sub_table)
        tag = "EngineSub";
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
                       : self == &g_app_sub_table ? 5
                       : self == &g_engine_sub_table ? 6 : 0;
        const unsigned c = ++s_calls[ti];
        if(c <= 20)
            LOG("local.call", "%s", d);
        else if(c % 2000 == 0)
        {
            LOG("local.call", "%s (x%u)", d, c);
        }
    }
#endif
    TrySubmitAmbxPath(a1);
    TrySubmitAmbxPath(a2);
    TrySubmitAmbxPath(a3);
    TrySubmitAmbxPath(a4);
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
static std::uint32_t __cdecl Flat_EngineMovieSeek(void* self, void* a1, void* a2, void*, void*, void*, void*)
{
    const int conn = EngineConnOf(self);
    const std::int64_t ms = (std::int64_t)(((std::uint64_t)(std::uintptr_t)a2 << 32) | (std::uint32_t)(std::uintptr_t)a1);
    [[maybe_unused]] const std::int64_t was = g_session.MovieTimeMs(conn);
    static std::atomic<unsigned> s_calls{0};
    const unsigned n = ++s_calls;
    if(n <= 10 || n % 500 == 0)
    {
        LOG("movie.seek_call", "asked %lld ms, movie at %lld (call %u)", (long long)ms, (long long)was, n);
    }
    if(g_session.SeekMovie(ms, 0, conn))
    {
        static std::atomic<unsigned> s_moves{0};
        const unsigned c = ++s_moves;
        if(c <= 20 || c % 200 == 0)
        {
            LOG("movie.seek", "%lld ms (was %lld) x%u", (long long)ms, (long long)was, c);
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
        LOG("movie.time", "answered %lld ms (call %u)", (long long)t, c);
    }
    return kStatusOk;
}

/* Core [1] = system version text, [2] = text for an error code. Both return a
 * char* (not a status): Far Cry 2 logs "connected to amBX System version %s"
 * with [1] straight after amBX_Init1, and [2] on failures. */
static std::uint32_t __cdecl Flat_CoreVersionText(void*, void*, void*, void*, void*, void*, void*)
{
    static const char kVersion[] = "1.1.0 (OpenRGB)";
    LOG("local.CoreVersion", "%s", kVersion);
    return (std::uint32_t)(std::uintptr_t)kVersion;
}

static std::uint32_t __cdecl Flat_CoreErrorText(void*, void* code, void*, void*, void*, void*, void*)
{
    static const char kText[] = "amBX error";
    LOG("local.CoreErrorText", "code=%u", (unsigned)(std::uintptr_t)code);
    return (std::uint32_t)(std::uintptr_t)kText;
}

/* Engine [8] / [9]: Philips sends op 11 with 1 / 0. Measured on Philips' engine:
 * the movie clock stops and the devices keep what they show (the BBB demo). */
static std::uint32_t __cdecl Flat_EngineMovieHold(void* self, void*, void*, void*, void*, void*, void*)
{
    g_session.HoldMovie(true, EngineConnOf(self));
    LOG("movie.hold", "-");
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_EngineMovieRelease(void* self, void*, void*, void*, void*, void*, void*)
{
    g_session.HoldMovie(false, EngineConnOf(self));
    LOG("movie.release", "-");
    return kStatusOk;
}

/* Engine [10] / [11] = IamBX_Movie::setFrozen(true / false) (Philips ambxrt.dll),
 * op 12 with 1 / 0. Measured: the clock stops and the devices go dark (HH). */
static std::uint32_t __cdecl Flat_EngineMovieFreeze(void* self, void*, void*, void*, void*, void*, void*)
{
    g_session.FreezeMovie(true, EngineConnOf(self));
    LOG("movie.freeze", "-");
    return kStatusOk;
}

static std::uint32_t __cdecl Flat_EngineMovieUnfreeze(void* self, void*, void*, void*, void*, void*, void*)
{
    g_session.FreezeMovie(false, EngineConnOf(self));
    LOG("movie.unfreeze", "-");
    return kStatusOk;
}

/* Philips ApplicationClient1::ConnectEngine(self, p1, p2, p3, out, timeout_ms).
 * The engine goes into the 4th argument. Older builds of this file wrote it to
 * p1 (always 0), so games got status OK with a NULL engine and never called it. */
static std::uint32_t __cdecl Flat_ConnectEngine(void*, void* p1, void* p2, void* p3, void* out, void* timeout,
                                                void*)
{
    LOG("local.ConnectEngine", "p1=%p p2=%p p3=%p out=%p timeout=%p", p1, p2, p3, out, timeout);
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

static std::atomic<bool> g_torn_down{false};

static std::uint32_t __cdecl Flat_RegisterApp(void* self, void* outBuf, void* appName, void* appVer, void* a4,
                                              void* a5, void* a6)
{
    LOG("local.RegisterApp", "name=%s ver=%s self=%p out=%p a4=%p a5=%p a6=%p", appName ? (const char*)appName : "-",
        appVer ? (const char*)appVer : "-", self, outBuf, a4, a5, a6);
    /* A game that released amBX and registers again starts from black, not
     * from what was left in the scene. */
    if(g_torn_down.exchange(false))
        g_session.Clear();
    if(outBuf)
        *(void**)outBuf = &g_app_table;
    EnsureRenderThread();
    TryHhBootstrap(appName ? (const char*)appName : nullptr);
    TryRd3Bootstrap(appName ? (const char*)appName : nullptr);
    TryLoadViewerChapter1();
    if(AllowExtHooks())
    {
        TryHookFspextFunctionTwo();
        EnsureExtHookPoller();
    }
    return kStatusOk;
}

/**
 * EngineClient1 slot 2 — Send(self, data, len, p3, p4, p5, timeout_ms).
 * Every amBX effect a CamBXCOM client makes (lights, fans, rumble, events,
 * movies, retracts) arrives here as markup: ambxrt builds IamBX on top of this
 * one call. Philips returns OK at once for len 0 and 2002 for NULL data.
 */
#ifdef GW_DEV_LOG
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
            LOG("engine.dump", "%s", path);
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
#endif

static std::uint32_t __cdecl Flat_EngineSend(void* self, void* data, void* len, void* p3, void* p4, void* p5,
                                             void* timeout)
{
    const std::size_t n = (std::size_t)(std::uintptr_t)len;
    if(n == 0 || !data)
    {
        LOG("engine.send_empty", "data=%p len=%u p3=%p p4=%p p5=%p t=%u", data, (unsigned)n, p3, p4, p5,
            (unsigned)(std::uintptr_t)timeout);
        return n == 0 ? kStatusOk : 0x7D2;
    }
#ifdef GW_DEV_LOG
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
        LOG("engine.send", "#%u len=%u p3=%p p4=%p p5=%p t=%u head=%s", count, (unsigned)n, p3, p4, p5,
            (unsigned)(std::uintptr_t)timeout, head);
    }
#endif
    if(n > 4u * 1024u * 1024u || IsBadReadPtr(data, n))
        return 0x7D2;
    /* No hh.clear here: HH sends retracts while Bink cinematics play, and a
     * clear on every send killed the cutscene lighting. */
#ifdef GW_DEV_LOG
    DumpEngineSend(count, data, n, p3, timeout);
#endif
    EnsureRenderThread();
    /* Flag 1 = a movie load (Philips ambxrt IamBX_Movie: seek 0, then Send with 1).
     * It runs on the movie clock, which the game moves with [5] seek / [10][11] freeze. */
    if((std::uintptr_t)p5 == 1 && AmbxPlayer::LooksLikeMarkup(data, n))
    {
        g_session.PlayMovie((const char*)data, n, true, EngineConnOf(self));
        LOG("movie.load", "flag 1: script runs on the movie clock");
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
    LOG("engine.release", "conn %d", conn);
    return kStatusOk;
}

/** EngineClient1 slot 12 (self) — Philips returns 2006 for a live engine. */
static std::uint32_t __cdecl Flat_EngineSlot12(void*, void*, void*, void*, void*, void*, void*)
{
    LOG("local.call", "Engine slot[12]");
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
    LOG("local.Teardown", "");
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
    LOG("amoeba.goal", "%s via %s", loc7, via ? via : "-");
}

static void PollAmoebaGoalFileEnv()
{
    char env[32]{};
    if(GW_DEV_ENV("OPENRGB_AMBX_GOAL", env, sizeof(env)) > 0)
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
                LOG("amoeba.goal", "rewrote baked location");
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
            LOG("amoeba.goal", "mouse hook failed");
            g_mouse_tid = 0;
            return;
        }
        LOG("amoeba.goal", "mouse hook on");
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
        const DWORD gh = GW_DEV_ENV("OPENRGB_AMBX_GOAL_HOOK", goal_hook, sizeof(goal_hook));
        /* amOEBA only: Defender shares this Zinc FunctionTwo path. */
        if(HostIsAmoeba())
        {
            if(!(gh > 0 && (goal_hook[0] == '0' || goal_hook[0] == 'n' || goal_hook[0] == 'N')))
                EnsureAmoebaGoalMouseHook();
            ApplyAmoebaGoalOverride(markup);
        }
        const std::size_t n = strnlen(markup, 512u * 1024u);
        LOG("ext.FunctionTwo", "n=%u head=%.40s", (unsigned)n, markup);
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
    LOG("ext.FunctionOne", "enter");
    int rc = g_ext_one_tramp ? g_ext_one_tramp() : 0;
    /* ZrtamBXLink FunctionOne returns 1 when the ready-flag is already set
     * (extension auto-init often runs once before Flash Setup). Defender's
     * ActionScript only enters readyToamBX when Setup == 0. */
    if(rc != 0)
    {
        LOG("ext.FunctionOne", "leave rc=%d -> 0 (Flash Setup)", rc);
        rc = 0;
    }
    else
    {
        LOG("ext.FunctionOne", "leave rc=0");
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
    LOG("ext.SetLight", "%s r=%.2f g=%.2f b=%.2f", loc ? loc : "-", r, g, b);
    LiveSetLight(loc, r, g, b);
    return CallExtSixStock(loc, r, g, b);
}

static int __cdecl Hook_Ext_FunctionSeven(char* loc, float intensity)
{
    LOG("ext.SetFan", "%s i=%.2f", loc ? loc : "-", intensity);
    LiveSetFan(loc, intensity);
    return CallExtSevenStock(loc, intensity);
}

static int __cdecl Hook_Ext_FunctionEight(char* loc, float seconds)
{
    LOG("ext.SetFade", "%s t=%.2f", loc ? loc : "-", seconds);
    LiveSetFade(loc, seconds);
    return CallExtEightStock(loc, seconds);
}

static int __cdecl Hook_Ext_FunctionNine(char* loc, char* wave, float speed, float intensity)
{
    LOG("ext.SetRumble", "%s wave=%s sp=%.2f i=%.2f", loc ? loc : "-", wave ? wave : "-", speed, intensity);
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
        LOG("ext.hook", "bad prologue %02X %02X %02X steal=%u", src[0], src[1], src[2], steal);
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
        LOG("ext.hook", "%s ok module=%ls addr=%p", it.tag, mod_name, p);
        ++ok;
    }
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
        LOG("ext.hook", "FunctionFour prologue %02X %02X %02X %02X %02X", src[0], src[1], src[2], src[3], src[4]);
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
    LOG("ext.hook", "FunctionFour ok module=%ls addr=%p safe=%p", mod_name, p, (const void*)g_ext_four_mod_str);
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
                    LOG("ext.hook", "FunctionTwo ok module=%ls addr=%p", me.szModule, p);
                    if(!g_ready_done.exchange(true))
                        ForceZrtReadyFlag();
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
                        LOG("ext.hook", "FunctionOne ok module=%ls addr=%p", me.szModule, p);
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
        LOG("ext.hook", "no FunctionTwo module yet");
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
    LOG("ext.hook", "ready-flag set @%08X", addr);
}

static void ExtHookPollMain()
{
    LOG("ext.poll", "start");
    for(int i = 0; i < 120 && !g_ext_hook_poll_stop.load(); ++i)
    {
        TryHookFspextFunctionTwo();
        if(g_ext_two_hooked.load() && !g_ready_done.load())
        {
            ForceZrtReadyFlag();
            g_ready_done = true;
        }
        if(g_ext_two_hooked.load() && g_ready_done.load())
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    LOG("ext.poll", "%s", g_ready_done.load() ? "done" : "gave up");
}

static void EnsureExtHookPoller()
{
    if(g_ext_hook_poll.joinable())
        return;
    LOG("ext.poll", "spawn");
    g_ext_hook_poll_stop = false;
    try
    {
        g_ext_hook_poll = std::thread(ExtHookPollMain);
    }
    catch(...)
    {
        LOG("ext.poll", "thread spawn failed");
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
        delete self;
        if(g_locks.load() == 0)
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
    LOG("amBX_EntryPoint", "ver=0x%08lX in=%p out=%p mode=local", (unsigned long)uVersion, pvIn, pvOut);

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

static IamBXCOMVtbl g_com_vtbl = {Com_QI,           Com_AddRef,        Com_Release,     Com_GetTypeInfoCount,
                                  Com_GetTypeInfo,  Com_GetIDsOfNames, Com_Invoke,      Com_EntryPoint};

static CamBXCOM* CreateCamBXCOM()
{
    auto* o = new (std::nothrow) CamBXCOM{};
    if(!o)
        return nullptr;
    o->vtbl = &g_com_vtbl;
    o->refs = 1;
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

#ifdef GW_DEV_LOG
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
#endif

} // namespace

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID)
{
    if(reason == DLL_PROCESS_ATTACH)
    {
        g_module = mod;
        DisableThreadLibraryCalls(mod);
        AmbxProxyAttach(mod);
    }
    else if(reason == DLL_PROCESS_DETACH)
    {
        StopAmoebaGoalMouseHook();
        StopExtHookPoller();
        StopRenderThread();
        GwUdp::PushEndSession("ambx_com");
        GW_CAPTURE(EndSession());
    }
    return TRUE;
}

extern "C" HRESULT STDAPICALLTYPE DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv)
{
    if(clsid != CLSID_CamBXCOM)
        return CLASS_E_CLASSNOTAVAILABLE;
#ifdef GW_DEV_LOG
    InstallCrashDump(); /* earliest safe point (not DllMain) */
#endif
    auto* f = new (std::nothrow) Factory{};
    if(!f)
        return E_OUTOFMEMORY;
    f->vtbl = &g_fac_vtbl;
    f->refs = 1;
    HRESULT hr = Fac_QI(f, riid, ppv);
    Fac_Release(f);
    return hr;
}
