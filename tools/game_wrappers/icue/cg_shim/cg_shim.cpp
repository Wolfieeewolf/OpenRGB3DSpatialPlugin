// SPDX-License-Identifier: GPL-2.0-only
// Corsair CgSDK proxy → GW01 SemanticCue (type 4) + wash RGB hint.
// Tee: if CgSDK_orig.x64_*.dll sits beside us, every call is forwarded and also tapped.

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "CgSDK.h"
#include "../../common/gw_udp_emit.h"
#include "../../common/gw_capture_log.h"
#include "../../common/gw_source_name.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{

constexpr unsigned kDefaultEventTtlMs = 1500;
constexpr std::uint64_t kHeartbeatMs = 1000;

std::mutex g_mu;
bool g_handshake = false;
CorsairError g_last_error = CE_Success;
char g_source[GwSource::kSourceBytes] = "cg:";
char g_game[128] = {};
std::unordered_map<std::string, int> g_priority; /* name → 0..255; missing → 128 */
std::unordered_map<std::string, std::uint64_t> g_states;  /* name → set tick */
std::unordered_map<std::string, std::uint64_t> g_events;  /* name → expire tick */
std::string g_winner;
std::uint64_t g_last_emit_ms = 0;

HMODULE g_orig = nullptr;
using FnBoolStr = bool (*)(const char*);
using FnBoolVoid = bool (*)(void);
using FnBoolMode = bool (*)(CorsairAccessMode);
using FnErr = CorsairError (*)(void);
using FnHandshake = CorsairProtocolDetails (*)(void);
using FnBoolStrStr = bool (*)(const char*, const char*);
using FnBoolStrFloat = bool (*)(const char*, float);

FnBoolStr t_SetGame = nullptr;
FnBoolStr t_SetState = nullptr;
FnBoolStr t_ClearState = nullptr;
FnBoolVoid t_ClearAllStates = nullptr;
FnBoolStr t_SetEvent = nullptr;
FnBoolVoid t_ClearAllEvents = nullptr;
FnBoolMode t_RequestControl = nullptr;
FnBoolMode t_ReleaseControl = nullptr;
FnErr t_GetLastError = nullptr;
FnHandshake t_Handshake = nullptr;
FnBoolStrStr t_SetStateWithKey = nullptr;
FnBoolStrStr t_ClearStateWithKey = nullptr;
FnBoolStrStr t_SetEventWithKey = nullptr;
FnBoolStr t_ShowProgress = nullptr;
FnBoolStr t_HideProgress = nullptr;
FnBoolStrFloat t_SetProgress = nullptr;

std::uint64_t NowMs()
{
    return GetTickCount64();
}

void InitSourceName()
{
    GwSource::FromHostExe(g_source, "cg:");
}

const char* Source()
{
    return g_source;
}

void SetErr(CorsairError e)
{
    g_last_error = e;
}

/** Log every CgSDK entry (names + optional key). Safe for nulls. */
void LogCall(const char* api, const char* a = nullptr, const char* b = nullptr)
{
    char detail[256];
    if(a && b)
        std::snprintf(detail, sizeof(detail), "%s key=%s", a[0] ? a : "(empty)", b[0] ? b : "(empty)");
    else if(a)
        std::snprintf(detail, sizeof(detail), "%s", a[0] ? a : "(empty)");
    else
        std::snprintf(detail, sizeof(detail), "-");
    GwCapture::LogApi(api, detail);
}

bool NeedHandshake()
{
    if(g_handshake)
        return true;
    SetErr(CE_ProtocolHandshakeMissing);
    return false;
}

/* MSVC: this DLL's HMODULE for GetModuleFileNameW. */
extern "C" IMAGE_DOS_HEADER __ImageBase;

void TryLoadOrig()
{
    if(g_orig)
        return;
    wchar_t path[MAX_PATH]{};
    if(!GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), path, MAX_PATH))
        return;
    wchar_t* slash = wcsrchr(path, L'\\');
    if(!slash)
        return;
    /* CgSDK.x64_2017.dll → CgSDK_orig.x64_2017.dll beside us (tee mode). */
    const wchar_t* leaf = slash + 1;
    std::wstring name = L"CgSDK_orig";
    if(const wchar_t* dot = wcschr(leaf, L'.'))
        name += dot;
    else
        name += L".x64_2015.dll";
    if(wcslen(name.c_str()) + 1 > (size_t)(MAX_PATH - (slash + 1 - path)))
        return;
    wcscpy_s(slash + 1, MAX_PATH - (size_t)(slash + 1 - path), name.c_str());
    g_orig = LoadLibraryW(path);
    if(!g_orig)
        return;
    t_SetGame = reinterpret_cast<FnBoolStr>(GetProcAddress(g_orig, "CgSdkSetGame"));
    t_SetState = reinterpret_cast<FnBoolStr>(GetProcAddress(g_orig, "CgSdkSetState"));
    t_ClearState = reinterpret_cast<FnBoolStr>(GetProcAddress(g_orig, "CgSdkClearState"));
    t_ClearAllStates = reinterpret_cast<FnBoolVoid>(GetProcAddress(g_orig, "CgSdkClearAllStates"));
    t_SetEvent = reinterpret_cast<FnBoolStr>(GetProcAddress(g_orig, "CgSdkSetEvent"));
    t_ClearAllEvents = reinterpret_cast<FnBoolVoid>(GetProcAddress(g_orig, "CgSdkClearAllEvents"));
    t_RequestControl = reinterpret_cast<FnBoolMode>(GetProcAddress(g_orig, "CgSdkRequestControl"));
    t_ReleaseControl = reinterpret_cast<FnBoolMode>(GetProcAddress(g_orig, "CgSdkReleaseControl"));
    t_GetLastError = reinterpret_cast<FnErr>(GetProcAddress(g_orig, "CgSdkGetLastError"));
    t_Handshake = reinterpret_cast<FnHandshake>(GetProcAddress(g_orig, "CgSdkPerformProtocolHandshake"));
    t_SetStateWithKey = reinterpret_cast<FnBoolStrStr>(GetProcAddress(g_orig, "CgSdkSetStateWithKey"));
    t_ClearStateWithKey = reinterpret_cast<FnBoolStrStr>(GetProcAddress(g_orig, "CgSdkClearStateWithKey"));
    t_SetEventWithKey = reinterpret_cast<FnBoolStrStr>(GetProcAddress(g_orig, "CgSdkSetEventWithKey"));
    t_ShowProgress = reinterpret_cast<FnBoolStr>(GetProcAddress(g_orig, "CgSdkShowProgressBar"));
    t_HideProgress = reinterpret_cast<FnBoolStr>(GetProcAddress(g_orig, "CgSdkHideProgressBar"));
    t_SetProgress = reinterpret_cast<FnBoolStrFloat>(GetProcAddress(g_orig, "CgSdkSetProgressBarValue"));
    GwCapture::LogApi("cgsdk.tee", "orig DLL loaded");
}

void ExpireEvents(std::uint64_t now)
{
    for(auto it = g_events.begin(); it != g_events.end();)
    {
        if(it->second <= now)
            it = g_events.erase(it);
        else
            ++it;
    }
}

int PriorityOf(const std::string& name)
{
    const auto it = g_priority.find(name);
    return it == g_priority.end() ? 128 : it->second;
}

std::string PickWinner(std::uint64_t now)
{
    ExpireEvents(now);
    std::string best;
    int best_p = -1;
    /* Events first so equal-priority ties favour flashes over env washes. */
    for(const auto& kv : g_events)
    {
        const int p = PriorityOf(kv.first);
        if(p > best_p)
        {
            best_p = p;
            best = kv.first;
        }
    }
    for(const auto& kv : g_states)
    {
        const int p = PriorityOf(kv.first);
        if(p > best_p)
        {
            best_p = p;
            best = kv.first;
        }
    }
    return best;
}

/** Chernobylite catalogue (exe strings) — wash RGB hint until plugin CgCueMap owns looks. */
std::uint32_t ColorForChernobylite(const std::string& name)
{
    struct Entry { const char* name; COLORREF color; };
    static const Entry kTable[] = {
        /* Env / ambient */
        {"SDKL_EnvAutumn", RGB(200, 120, 40)},
        {"SDKL_EnvDarkGrey", RGB(70, 90, 110)},
        {"SDKL_EnvDarkBlue", RGB(30, 50, 150)},
        {"SDKL_UnderwaterCyan", RGB(20, 190, 210)},
        {"SDKL_Fog", RGB(150, 155, 165)},
        {"SDKL_Corrosive", RGB(120, 230, 40)},
        {"SDKL_Gas", RGB(190, 230, 40)},
        {"SDKL_Smoke", RGB(75, 75, 80)},
        {"SDKL_Alarm", RGB(255, 140, 0)},
        /* Events / pulses */
        {"SDKL_PulseBarRed", RGB(255, 28, 28)},
        {"SDKL_PulseBarGreen", RGB(40, 255, 70)},
        {"SDKL_PulseStarGreen", RGB(90, 255, 120)},
        {"SDKL_AlertEdgesRed", RGB(255, 35, 35)},
        {"SDKL_AlertEdgesGreen", RGB(40, 255, 90)},
        {"SDKL_BloodSplatter", RGB(190, 0, 25)},
        {"SDKL_SplashRed", RGB(255, 45, 45)},
    };
    for(const Entry& e : kTable)
    {
        if(name == e.name)
            return e.color;
    }
    return 0; /* miss */
}

/** Keyword / hash fallback for other CgSDK titles until per-game tables exist. */
std::uint32_t ColorForName(const std::string& name)
{
    if(name.empty())
        return RGB(0, 0, 0);
    if(const std::uint32_t chernobyl = ColorForChernobylite(name))
        return chernobyl;

    std::string lower = name;
    for(char& c : lower)
    {
        if(c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    auto has = [&](const char* s) { return lower.find(s) != std::string::npos; };
    if(has("blood") || has("splash") || (has("pulse") && has("red")) || (has("alert") && has("red")))
        return RGB(255, 30, 30);
    if(has("fire") || has("explosion") || has("attack") || has("bees"))
        return RGB(255, 90, 20);
    if(has("underwater") || has("cyan") || has("water") || has("ice") || has("cold"))
        return RGB(20, 190, 210);
    if(has("night") || (has("dark") && has("blue")))
        return RGB(30, 50, 150);
    if(has("autumn") || has("menu") || has("coin") || has("day") || has("sun") || has("desert"))
        return RGB(200, 120, 40);
    if(has("corrosive") || has("radiation") || has("chernobyl") || has("hazard") || has("gas"))
        return RGB(120, 230, 40);
    if(has("smoke") || has("fog") || has("grey") || has("gray"))
        return RGB(90, 95, 105);
    if(has("alarm") || has("orange"))
        return RGB(255, 140, 0);
    if(has("green") || has("pulse") || has("alert"))
        return RGB(40, 255, 80);
    /* Stable hash hue for unknown names. */
    unsigned h = 2166136261u;
    for(unsigned char c : name)
        h = (h ^ c) * 16777619u;
    return RGB((h >> 0) & 0xFF, (h >> 8) & 0xFF, (h >> 16) & 0xFF);
}

/** When iCUE GameSdkEffects pack is missing, seed sane priorities (events > hazards > env). */
void SeedBuiltinPriorities(const char* game)
{
    if(!game)
        return;
    std::string g = game;
    for(char& c : g)
    {
        if(c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    if(g.find("chernobyl") == std::string::npos)
        return;

    struct P { const char* name; int prio; };
    static const P kPrio[] = {
        {"SDKL_BloodSplatter", 240},
        {"SDKL_SplashRed", 235},
        {"SDKL_AlertEdgesRed", 220},
        {"SDKL_AlertEdgesGreen", 215},
        {"SDKL_PulseBarRed", 200},
        {"SDKL_PulseBarGreen", 195},
        {"SDKL_PulseStarGreen", 190},
        {"SDKL_Alarm", 170},
        {"SDKL_Gas", 160},
        {"SDKL_Smoke", 155},
        {"SDKL_Corrosive", 150},
        {"SDKL_UnderwaterCyan", 100},
        {"SDKL_Fog", 90},
        {"SDKL_EnvDarkBlue", 80},
        {"SDKL_EnvDarkGrey", 70},
        {"SDKL_EnvAutumn", 60},
    };
    for(const P& e : kPrio)
        g_priority[e.name] = e.prio;
}

void EmitWinnerLocked(bool force)
{
    const std::uint64_t now = NowMs();
    ExpireEvents(now);
    const std::string win = PickWinner(now);
    if(!force && win == g_winner && now < g_last_emit_ms + kHeartbeatMs)
        return;
    g_winner = win;
    g_last_emit_ms = now;

    /* SemanticCue type 4 — names + priorities; wash RGB hint for Cue destination map. */
    const std::uint32_t color = ColorForName(win);
    GwUdp::CueKind win_kind = GwUdp::CueKind::None;
    std::uint8_t win_prio = 0;
    if(!win.empty())
    {
        win_prio = static_cast<std::uint8_t>(std::clamp(PriorityOf(win), 0, 255));
        if(g_events.find(win) != g_events.end())
            win_kind = GwUdp::CueKind::Event;
        else if(g_states.find(win) != g_states.end())
            win_kind = GwUdp::CueKind::State;
    }

    std::vector<GwUdp::SemanticCueActive> actives;
    actives.reserve(g_states.size() + g_events.size());
    for(const auto& kv : g_events)
    {
        GwUdp::SemanticCueActive a;
        a.name = kv.first.c_str();
        a.kind = GwUdp::CueKind::Event;
        a.priority = static_cast<std::uint8_t>(std::clamp(PriorityOf(kv.first), 0, 255));
        actives.push_back(a);
    }
    for(const auto& kv : g_states)
    {
        GwUdp::SemanticCueActive a;
        a.name = kv.first.c_str();
        a.kind = GwUdp::CueKind::State;
        a.priority = static_cast<std::uint8_t>(std::clamp(PriorityOf(kv.first), 0, 255));
        actives.push_back(a);
    }
    const std::uint8_t active_n =
        actives.size() > 16 ? 16 : static_cast<std::uint8_t>(actives.size());

    GwUdp::EmitSemanticCue(Source(),
                           g_game[0] ? g_game : nullptr,
                           win.empty() ? nullptr : win.c_str(),
                           win_kind,
                           win_prio,
                           color,
                           true,
                           actives.empty() ? nullptr : actives.data(),
                           active_n);

    char detail[512];
    int n = std::snprintf(detail, sizeof(detail), "game=%s winner=%s kind=%u prio=%u color=%06lX states=%zu[",
                          g_game[0] ? g_game : "(none)", win.empty() ? "(none)" : win.c_str(),
                          (unsigned)win_kind, (unsigned)win_prio,
                          (unsigned long)(color & 0xFFFFFFu), g_states.size());
    bool first = true;
    for(const auto& kv : g_states)
    {
        if(n <= 0 || (size_t)n >= sizeof(detail) - 8)
            break;
        n += std::snprintf(detail + n, sizeof(detail) - (size_t)n, "%s%s", first ? "" : ",", kv.first.c_str());
        first = false;
    }
    if(n > 0 && (size_t)n < sizeof(detail) - 16)
        n += std::snprintf(detail + n, sizeof(detail) - (size_t)n, "] events=%zu[", g_events.size());
    first = true;
    for(const auto& kv : g_events)
    {
        if(n <= 0 || (size_t)n >= sizeof(detail) - 8)
            break;
        n += std::snprintf(detail + n, sizeof(detail) - (size_t)n, "%s%s", first ? "" : ",", kv.first.c_str());
        first = false;
    }
    if(n > 0 && (size_t)n < sizeof(detail) - 2)
        std::snprintf(detail + n, sizeof(detail) - (size_t)n, "]");
    GwCapture::LogApi("cgsdk.winner", detail);
}

void LoadPrioritiesLocked(const char* game)
{
    g_priority.clear();
    if(!game || !game[0])
        return;
    const char* roots[] = {
        "C:\\ProgramData\\Corsair\\CUE5\\GameSDKEffects",
        "C:\\ProgramData\\Corsair\\CUE4\\GameSdkEffects",
        "C:\\ProgramData\\Corsair\\CUE\\GameSdkEffects",
    };
    char path[MAX_PATH]{};
    FILE* f = nullptr;
    for(const char* root : roots)
    {
        std::snprintf(path, sizeof(path), "%s\\%s\\priorities.cfg", root, game);
        if(fopen_s(&f, path, "r") == 0 && f)
            break;
        f = nullptr;
    }
    if(!f)
    {
        SetErr(CE_MissingPrioritiesFile);
        SeedBuiltinPriorities(game);
        char miss[128];
        std::snprintf(miss, sizeof(miss), "priorities.cfg missing — seeded %zu builtins for %s",
                      g_priority.size(), game);
        GwCapture::LogApi("cgsdk.priorities", miss);
        return;
    }
    char line[256];
    while(fgets(line, sizeof(line), f))
    {
        char* eq = strchr(line, '=');
        if(!eq)
            continue;
        *eq = 0;
        char* name = line;
        while(*name == ' ' || *name == '\t')
            ++name;
        char* end = name + std::strlen(name);
        while(end > name && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n'))
            *--end = 0;
        int prio = std::atoi(eq + 1);
        if(prio < 0)
            prio = 0;
        if(prio > 255)
            prio = 255;
        if(name[0])
            g_priority[name] = prio;
    }
    fclose(f);
    char detail[96];
    std::snprintf(detail, sizeof(detail), "loaded %zu priorities for %s", g_priority.size(), game);
    GwCapture::LogApi("cgsdk.priorities", detail);
}

} // namespace

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID)
{
    if(reason == DLL_PROCESS_ATTACH)
    {
        InitSourceName();
        GwCapture::BeginSession();
        GwCapture::LogApi("cgsdk.attach", Source());
        TryLoadOrig();
    }
    else if(reason == DLL_PROCESS_DETACH)
    {
        GwCapture::LogApi("cgsdk.detach", Source());
        GwUdp::PushEndSession(Source());
        if(g_orig)
        {
            FreeLibrary(g_orig);
            g_orig = nullptr;
        }
    }
    return TRUE;
}

extern "C" {

__declspec(dllexport) CorsairProtocolDetails CgSdkPerformProtocolHandshake(void)
{
    TryLoadOrig();
    LogCall("cgsdk.handshake", t_Handshake ? "tee" : "local");
    if(t_Handshake)
    {
        CorsairProtocolDetails d = t_Handshake();
        std::lock_guard<std::mutex> lock(g_mu);
        g_handshake = true;
        SetErr(CE_Success);
        return d;
    }
    static const char kSdk[] = "OpenRGB-CgSDK-3.0";
    static const char kSrv[] = "OpenRGB-Spatial";
    CorsairProtocolDetails d{};
    d.sdkVersion = kSdk;
    d.serverVersion = kSrv;
    d.sdkProtocolVersion = 3;
    d.serverProtocolVersion = 3;
    d.breakingChanges = false;
    std::lock_guard<std::mutex> lock(g_mu);
    g_handshake = true;
    SetErr(CE_Success);
    return d;
}

__declspec(dllexport) CorsairError CgSdkGetLastError(void)
{
    /* Hot path — do not log (games may poll). */
    if(t_GetLastError)
        return t_GetLastError();
    std::lock_guard<std::mutex> lock(g_mu);
    return g_last_error;
}

__declspec(dllexport) bool CgSdkRequestControl(CorsairAccessMode mode)
{
    char d[48];
    std::snprintf(d, sizeof(d), "mode=%d", (int)mode);
    LogCall("cgsdk.request_control", d);
    if(t_RequestControl)
        return t_RequestControl(mode);
    std::lock_guard<std::mutex> lock(g_mu);
    if(!NeedHandshake())
        return false;
    SetErr(CE_Success);
    return true;
}

__declspec(dllexport) bool CgSdkReleaseControl(CorsairAccessMode mode)
{
    char d[48];
    std::snprintf(d, sizeof(d), "mode=%d", (int)mode);
    LogCall("cgsdk.release_control", d);
    if(t_ReleaseControl)
        return t_ReleaseControl(mode);
    std::lock_guard<std::mutex> lock(g_mu);
    if(!NeedHandshake())
        return false;
    SetErr(CE_Success);
    return true;
}

__declspec(dllexport) bool CgSdkSetGame(const char* gameName)
{
    LogCall("cgsdk.set_game", gameName);
    if(t_SetGame)
        t_SetGame(gameName);
    std::lock_guard<std::mutex> lock(g_mu);
    if(!NeedHandshake())
        return false;
    if(!gameName || !gameName[0])
    {
        SetErr(CE_InvalidArguments);
        return false;
    }
    /* Real SDK can crash on a second SetGame — we replace state instead. */
    std::snprintf(g_game, sizeof(g_game), "%s", gameName);
    g_states.clear();
    g_events.clear();
    g_winner.clear();
    LoadPrioritiesLocked(g_game);
    SetErr(CE_Success);
    EmitWinnerLocked(true);
    return true;
}

__declspec(dllexport) bool CgSdkSetState(const char* stateName)
{
    LogCall("cgsdk.set_state", stateName);
    if(t_SetState)
        t_SetState(stateName);
    std::lock_guard<std::mutex> lock(g_mu);
    if(!NeedHandshake())
        return false;
    if(!stateName || !stateName[0])
    {
        SetErr(CE_InvalidArguments);
        return false;
    }
    g_states[stateName] = NowMs();
    SetErr(CE_Success);
    EmitWinnerLocked(true);
    return true;
}

__declspec(dllexport) bool CgSdkClearState(const char* stateName)
{
    LogCall("cgsdk.clear_state", stateName);
    if(t_ClearState)
        t_ClearState(stateName);
    std::lock_guard<std::mutex> lock(g_mu);
    if(!NeedHandshake())
        return false;
    if(!stateName)
    {
        SetErr(CE_InvalidArguments);
        return false;
    }
    g_states.erase(stateName);
    SetErr(CE_Success);
    EmitWinnerLocked(true);
    return true;
}

__declspec(dllexport) bool CgSdkClearAllStates(void)
{
    LogCall("cgsdk.clear_all_states");
    if(t_ClearAllStates)
        t_ClearAllStates();
    std::lock_guard<std::mutex> lock(g_mu);
    if(!NeedHandshake())
        return false;
    g_states.clear();
    SetErr(CE_Success);
    EmitWinnerLocked(true);
    return true;
}

__declspec(dllexport) bool CgSdkSetEvent(const char* eventName)
{
    LogCall("cgsdk.set_event", eventName);
    if(t_SetEvent)
        t_SetEvent(eventName);
    std::lock_guard<std::mutex> lock(g_mu);
    if(!NeedHandshake())
        return false;
    if(!eventName || !eventName[0])
    {
        SetErr(CE_InvalidArguments);
        return false;
    }
    g_events[eventName] = NowMs() + kDefaultEventTtlMs;
    SetErr(CE_Success);
    EmitWinnerLocked(true);
    return true;
}

__declspec(dllexport) bool CgSdkClearAllEvents(void)
{
    LogCall("cgsdk.clear_all_events");
    if(t_ClearAllEvents)
        t_ClearAllEvents();
    std::lock_guard<std::mutex> lock(g_mu);
    if(!NeedHandshake())
        return false;
    g_events.clear();
    SetErr(CE_Success);
    EmitWinnerLocked(true);
    return true;
}

__declspec(dllexport) bool CgSdkSetStateWithKey(const char* stateName, const char* key)
{
    LogCall("cgsdk.set_state_key", stateName, key);
    if(t_SetStateWithKey)
        t_SetStateWithKey(stateName, key);
    /* Always update our tap state so lighting + catalogue stay complete. */
    return CgSdkSetState(stateName);
}

__declspec(dllexport) bool CgSdkClearStateWithKey(const char* stateName, const char* key)
{
    LogCall("cgsdk.clear_state_key", stateName, key);
    if(t_ClearStateWithKey)
        t_ClearStateWithKey(stateName, key);
    return CgSdkClearState(stateName);
}

__declspec(dllexport) bool CgSdkSetEventWithKey(const char* eventName, const char* key)
{
    LogCall("cgsdk.set_event_key", eventName, key);
    if(t_SetEventWithKey)
        t_SetEventWithKey(eventName, key);
    return CgSdkSetEvent(eventName);
}

__declspec(dllexport) bool CgSdkShowProgressBar(const char* name)
{
    LogCall("cgsdk.progress_show", name);
    if(t_ShowProgress)
        return t_ShowProgress(name);
    std::lock_guard<std::mutex> lock(g_mu);
    if(!NeedHandshake())
        return false;
    SetErr(CE_Success);
    return true;
}

__declspec(dllexport) bool CgSdkHideProgressBar(const char* name)
{
    LogCall("cgsdk.progress_hide", name);
    if(t_HideProgress)
        return t_HideProgress(name);
    std::lock_guard<std::mutex> lock(g_mu);
    if(!NeedHandshake())
        return false;
    SetErr(CE_Success);
    return true;
}

__declspec(dllexport) bool CgSdkSetProgressBarValue(const char* name, float value)
{
    char d[96];
    std::snprintf(d, sizeof(d), "%.3f", value);
    LogCall("cgsdk.progress_value", name, d);
    if(t_SetProgress)
        return t_SetProgress(name, value);
    std::lock_guard<std::mutex> lock(g_mu);
    if(!NeedHandshake())
        return false;
    SetErr(CE_Success);
    return true;
}

} // extern "C"
