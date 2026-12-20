// SPDX-License-Identifier: GPL-2.0-or-later
// Drop-in amBXLink.dll for Zinc Flash titles (amOEBA / amBX Defender).
//
// Flash → Zinc extension (aLink / ZrtamBXLink) → these exports → optional Philips
// forward plus AmbxEngine::Session → GW01. FunctionTwo / SendScript carry markup.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../../common/gw_capture_log.h"
#include "../../common/gw_udp_emit.h"
#include "../cube/ambx_engine.h"
#include "../player/ambx_player.h"

#include <cstdio>
#include <cstring>

namespace
{

HMODULE g_self = nullptr;
HMODULE g_philips = nullptr;
AmbxEngine::Session g_session;

using FnOne = void(__cdecl*)();
using FnTwo = void(__cdecl*)(const unsigned char*);
using FnThree = void(__cdecl*)();
using FnFour = const unsigned char*(__cdecl*)();
using FnFive = int(__cdecl*)(const unsigned char*);

FnOne g_one = nullptr;
FnTwo g_two = nullptr;
FnThree g_three = nullptr;
FnFour g_four = nullptr;
FnFive g_five = nullptr;

void Log(const char* api, const char* detail)
{
    GwCapture::LogApi(api, detail ? detail : "");
}

std::wstring PhilipsPath()
{
    wchar_t local[MAX_PATH]{};
    if(GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0)
        return {};
    std::wstring path = local;
    path += L"\\OpenRGB\\ambx\\amBXLink.dll.philips.dll";
    return path;
}

bool EnsurePhilips()
{
    if(g_philips)
        return g_two != nullptr || g_one != nullptr;
    const std::wstring path = PhilipsPath();
    if(!path.empty())
        g_philips = LoadLibraryW(path.c_str());
    if(!g_philips)
    {
        wchar_t mod[MAX_PATH]{};
        if(GetModuleFileNameW(g_self, mod, MAX_PATH))
        {
            std::wstring aside = mod;
            const size_t slash = aside.find_last_of(L"\\/");
            if(slash != std::wstring::npos)
                aside.resize(slash + 1);
            aside += L"amBXLink.dll.philips.dll";
            g_philips = LoadLibraryW(aside.c_str());
            if(!g_philips)
            {
                aside.resize(slash + 1);
                aside += L"amBXLink.dll.openrgb.bak";
                g_philips = LoadLibraryW(aside.c_str());
            }
        }
    }
    if(!g_philips)
    {
        Log("amBXLink", "philips LoadLibrary failed (OpenRGB-only ok)");
        return false;
    }
    g_one = (FnOne)GetProcAddress(g_philips, "FunctionOne");
    g_two = (FnTwo)GetProcAddress(g_philips, "FunctionTwo");
    g_three = (FnThree)GetProcAddress(g_philips, "FunctionThree");
    g_four = (FnFour)GetProcAddress(g_philips, "FunctionFour");
    g_five = (FnFive)GetProcAddress(g_philips, "FunctionFive");
    Log("amBXLink", "philips loaded");
    return true;
}

void SubmitMarkup(const unsigned char* p)
{
    if(!p)
        return;
    const char* s = (const char*)p;
    const std::size_t n = strnlen(s, 512u * 1024u);
    if(n < 8)
        return;
    if(!AmbxPlayer::LooksLikeMarkup((const unsigned char*)s, n) && !(s[0] == '<' && n > 8))
        return;
    const AmbxPlayer::SubmitResult r = g_session.Submit(s, n);
    char detail[192];
    std::snprintf(detail,
                  sizeof(detail),
                  "ok=%d objs=%d n=%u head=%.48s",
                  r.ok ? 1 : 0,
                  r.objects,
                  (unsigned)n,
                  s);
    Log("amBXLink.markup", detail);
}

} // namespace

extern "C" {

__declspec(dllexport) void __cdecl FunctionOne()
{
    GwCapture::BeginSession();
    EnsurePhilips();
    Log("FunctionOne", "init");
    g_session.Start();
    if(g_one)
        g_one();
}

__declspec(dllexport) void __cdecl FunctionTwo(const unsigned char* markup)
{
    EnsurePhilips();
    SubmitMarkup(markup);
    if(g_two)
        g_two(markup);
}

__declspec(dllexport) void __cdecl FunctionThree()
{
    EnsurePhilips();
    Log("FunctionThree", "shutdown");
    if(g_three)
        g_three();
    g_session.Stop();
    GwUdp::PushEndSession("amBXLink");
    GwCapture::EndSession();
}

__declspec(dllexport) const unsigned char* __cdecl FunctionFour()
{
    EnsurePhilips();
    if(g_four)
    {
        const unsigned char* v = g_four();
        Log("FunctionFour", v ? (const char*)v : "(null)");
        return v;
    }
    static const unsigned char kFallback[] = "OpenRGB amBXLink";
    return kFallback;
}

__declspec(dllexport) int __cdecl FunctionFive(const unsigned char* app)
{
    EnsurePhilips();
    char d[96];
    std::snprintf(d, sizeof(d), "app=%s", app ? (const char*)app : "-");
    Log("FunctionFive", d);
    if(g_five)
        return g_five(app);
    return 0;
}

__declspec(dllexport) void __cdecl SendScript(const unsigned char* markup)
{
    FunctionTwo(markup);
}

__declspec(dllexport) int __cdecl Setup(const unsigned char* app)
{
    FunctionOne();
    char d[96];
    std::snprintf(d, sizeof(d), "Setup %s", app ? (const char*)app : "-");
    Log("Setup", d);
    if(g_five)
    {
        const int running = g_five(app);
        return running == 1 ? 1 : 0;
    }
    return 0;
}

__declspec(dllexport) void __cdecl SetLight(const char* loc, double r, double g, double b)
{
    char d[96];
    std::snprintf(d, sizeof(d), "%s r=%.2f g=%.2f b=%.2f", loc ? loc : "-", r, g, b);
    Log("SetLight", d);
    g_session.LiveSetLight(loc, (float)r, (float)g, (float)b);
}

__declspec(dllexport) void __cdecl SetFan(const char* loc, double intensity)
{
    char d[80];
    std::snprintf(d, sizeof(d), "%s i=%.2f", loc ? loc : "-", intensity);
    Log("SetFan", d);
    g_session.LiveSetFan(loc, (float)intensity);
}

__declspec(dllexport) void __cdecl SetFade(const char* loc, double seconds)
{
    char d[80];
    std::snprintf(d, sizeof(d), "%s t=%.2f", loc ? loc : "-", seconds);
    Log("SetFade", d);
    g_session.LiveSetFade(loc, (float)seconds);
}

__declspec(dllexport) void __cdecl SetRumble(const char* loc, const char* wave, double speed, double intensity)
{
    char d[96];
    std::snprintf(d,
                  sizeof(d),
                  "%s wave=%s sp=%.2f i=%.2f",
                  loc ? loc : "-",
                  wave ? wave : "-",
                  speed,
                  intensity);
    Log("SetRumble", d);
    g_session.LiveSetRumble(loc, wave, (float)speed, (float)intensity);
}

__declspec(dllexport) const unsigned char* __cdecl AmbxLink_GetVersion()
{
    return FunctionFour();
}

__declspec(dllexport) int __cdecl CheckRunning(const unsigned char* app)
{
    return FunctionFive(app);
}

__declspec(dllexport) void __cdecl ShutDown()
{
    FunctionThree();
}

__declspec(dllexport) void __cdecl UpdateDevs(int v)
{
    char d[32];
    std::snprintf(d, sizeof(d), "%d", v);
    Log("UpdateDevs", d);
}

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID)
{
    if(reason == DLL_PROCESS_ATTACH)
    {
        g_self = mod;
        DisableThreadLibraryCalls(mod);
    }
    else if(reason == DLL_PROCESS_DETACH)
    {
        g_session.Stop();
        GwUdp::PushEndSession("amBXLink");
        if(g_philips)
        {
            FreeLibrary(g_philips);
            g_philips = nullptr;
        }
    }
    return TRUE;
}

} // extern "C"
