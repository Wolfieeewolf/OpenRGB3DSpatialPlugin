// SPDX-License-Identifier: GPL-2.0-or-later
// Metamorphabet amBX mod: the shim. Built as dinput8.dll and put beside Metamorphabet.exe with the
// mod folder (amBX\metamorphabet.fx + amBX\fx\*.fx). The game loads it (Adobe AIR imports
// dinput8.dll); every real DirectInput call goes on to Windows' own dinput8.dll.
//
// Inside the game it listens for events from the patched _content.swf (127.0.0.1:37771), runs the
// fx rules and sends lights, fans and rumble straight to the OpenRGB plugin through the SDK server,
// like the other amBX shims. No Philips amBX engine and no separate program.
//
// Wire format from the mod, one line each (x -1 left..1 right, y -1 top..1 bottom of the screen):
//   S <set>            letter / scene set became active ("A".."Z", "Title", "Menu", "nav")
//   P <phase> <frames> a letter's animation phase began (frames at 60 fps)
//   E <event> <v>      one-shot sound event, v 0..1
//   R <event> <v>      rolling (sustained) sound, resent every >=100 ms while it lasts
//   M <name> <v> <x> <y> [rrggbb]  a moving thing: how fast, where, its colour
//   A <x> <y>          place of the next event;  C <rrggbb>  colour of the thing it is about
//                      (C alone: not known)
//   B <rrggbb>         the scene's background colour changed
//   T <x> <y> press;  X <x> <y> finger moved;  L lifted;  D <speed> drag speed
//   G <Part> / U <Part> a part was grabbed / let go
//
// What the lights, fans and rumble do is worked out in meta_engine.cpp. Everything goes dark and
// still while the game is not the foreground window or not connected.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#include "meta_engine.h"
#include "../../../cube/ambx_cube.h"
#include "../../../player/ambx_player.h"
#include "../../../../common/gw_sdk_client.h"
#include "../../../../common/gw_udp_emit.h"

namespace
{

#ifdef GW_DEV_LOG
/* Log: amBX\meta_ambx.log in the mod folder (the game has no console). */
FILE* g_out = nullptr;
void Say(const char* fmt, ...)
{
    if(!g_out)
        return;
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(g_out, fmt, ap);
    va_end(ap);
    std::fflush(g_out);
}
#else
#define Say(...) ((void)0)
#endif

double Now()
{
    using Clock = std::chrono::steady_clock;
    static const Clock::time_point t0 = Clock::now();
    return std::chrono::duration<double>(Clock::now() - t0).count();
}

std::mutex g_mx; /* the engine: lines come in on one thread, frames go out on another */
std::string g_fx_path;
#ifdef GW_DEV_LOG
FILE* g_log = nullptr;
#endif

void OnLine(const std::string& line)
{
#ifdef GW_DEV_LOG
    if(g_log)
    {
        std::fprintf(g_log, "%.3f %s\n", Now(), line.c_str());
        std::fflush(g_log);
    }
#endif
    std::lock_guard<std::mutex> lock(g_mx);
    MetaEngine::Line(line, Now());
}

/* ---- The game window: lights and feel only run while it is in front ---------------- */

std::atomic<bool> g_connected{false};

HWND FindGameWindow()
{
    static HWND cached = nullptr;
    if(cached && IsWindow(cached) && IsWindowVisible(cached))
        return cached;
    cached = nullptr;
    EnumWindows(
        [](HWND h, LPARAM) -> BOOL {
            if(!IsWindowVisible(h) || GetWindow(h, GW_OWNER))
                return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            RECT r;
            GetClientRect(h, &r);
            if(pid == GetCurrentProcessId() && r.right - r.left > 200)
            {
                cached = h;
                return FALSE;
            }
            return TRUE;
        },
        0);
    return cached;
}

bool GameInFront()
{
    HWND h = FindGameWindow();
    if(!h || IsIconic(h))
        return false;
    DWORD gp = 0, fp = 0;
    GetWindowThreadProcessId(h, &gp);
    GetWindowThreadProcessId(GetForegroundWindow(), &fp);
    return gp == fp;
}

/* ---- Output loop ---------------------------------------------------------------- */

std::atomic<bool> g_quit{false};

constexpr const char* kSource = "metamorphabet_ambx";

/* One amBX frame to the plugin. A stopped rumble is simply not set; the frame sender then sends
   zero once. */
void EmitOut(const MetaEngine::Output& o)
{
    AmbxPlayer::Frame f;
    for(int i = 0; i < MetaEngine::kCells; ++i)
    {
        f.light[i] = {o.light[i].r, o.light[i].g, o.light[i].b};
        f.light_target[i] = f.light[i];
        f.light_set[i] = true;
        f.light_rank[i] = AmbxPlayer::DirectLightRank();
    }
    for(int c = 0; c < MetaEngine::kSpots; ++c)
    {
        f.fan[c] = o.fan[c];
        f.fan_set[c] = true;
        if(o.rumble[c].level <= 0.f)
            continue;
        f.rumble[c].waveform = o.rumble[c].wave;
        f.rumble[c].intensity = o.rumble[c].level;
        f.rumble[c].speed = o.rumble[c].speed;
        f.rumble_set[c] = true;
    }
    AmbxCube::EmitPlayerFrame(f);
}

bool Changed(const MetaEngine::Output& a, const MetaEngine::Output& b)
{
    for(int i = 0; i < MetaEngine::kCells; ++i)
        if(std::fabs(a.light[i].r - b.light[i].r) + std::fabs(a.light[i].g - b.light[i].g) +
               std::fabs(a.light[i].b - b.light[i].b) > 0.004f)
            return true;
    for(int c = 0; c < MetaEngine::kSpots; ++c)
    {
        const MetaEngine::Rumble &x = a.rumble[c], &y = b.rumble[c];
        if(a.fan[c] != b.fan[c] || x.level != y.level || (x.level > 0 && (x.wave != y.wave || x.speed != y.speed)))
            return true;
    }
    return false;
}

void Render()
{
    MetaEngine::Output sent;
    bool seen_window = false, active = false;
    double next_keep = 0, next_reload = 0, next_focus = 0;
    while(!g_quit)
    {
        const double now = Now();
        MetaEngine::Output out;
        if(now >= next_focus)
        {
            next_focus = now + 0.25;
            if(FindGameWindow())
                seen_window = true;
            else if(seen_window)
                break; /* the game is closing: dark and still below */
            active = g_connected && GameInFront();
        }
        {
            std::lock_guard<std::mutex> lock(g_mx);
            if(now >= next_reload)
            {
                next_reload = now + 0.5;
                const int rules = MetaEngine::LoadFx(g_fx_path);
                if(rules >= 0)
                    Say("fx: %d rules\n", rules);
            }
            if(!active)
                MetaEngine::StopFeel();
            MetaEngine::Tick(now, active, out);
        }
        /* a frame at least once a second keeps the plugin's link alive */
        if(now >= next_keep || Changed(out, sent))
        {
            EmitOut(out);
            sent = out;
            next_keep = now + 1.0;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    /* clean end: everything dark and still, and the plugin told the game has gone */
    EmitOut(MetaEngine::Output());
    GwUdp::ClearDevices();
    GwSdk::EndSession(kSource);
    g_quit = true;
}

std::string ExeDir()
{
    char p[MAX_PATH]{};
    GetModuleFileNameA(nullptr, p, MAX_PATH);
    std::string s = p;
    return s.substr(0, s.find_last_of("\\/"));
}

/* The mod folder: amBX\ beside this DLL (and the game). */
std::string ModDir()
{
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&ModDir, &self);
    char p[MAX_PATH]{};
    GetModuleFileNameA(self, p, MAX_PATH);
    std::string s = p;
    return s.substr(0, s.find_last_of("\\/")) + "\\amBX";
}

} // namespace

DWORD WINAPI ShimMain(LPVOID)
{
    const std::string mod = ModDir();
    const std::string game = ExeDir();
    int port = 37771;
#ifdef GW_DEV_LOG
    g_out = std::fopen((mod + "\\meta_ambx.log").c_str(), "w");
    if(GetFileAttributesA((mod + "\\events.on").c_str()) != INVALID_FILE_ATTRIBUTES)
        g_log = std::fopen((mod + "\\events.log").c_str(), "w"); /* every event, for writing fx */
#endif

    if(!MetaEngine::LoadPalettes(game + "\\_assets\\xml\\palettes.xml"))
        Say("palettes.xml not found\n");
    g_fx_path = mod + "\\metamorphabet.fx";

    std::thread render(Render);

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    BOOL yes = TRUE;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
    if(bind(srv, (sockaddr*)&addr, sizeof(addr)) != 0 || listen(srv, 1) != 0)
    {
        Say("cannot listen on 127.0.0.1:%d\n", port);
        g_quit = true;
    }
    else
        Say("listening on 127.0.0.1:%d\n", port);

    while(!g_quit)
    {
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(srv, &rd);
        timeval tv{0, 200000};
        if(select(0, &rd, nullptr, nullptr, &tv) <= 0)
            continue;
        SOCKET c = accept(srv, nullptr, nullptr);
        if(c == INVALID_SOCKET)
            continue;
        Say("game connected\n");
        g_connected = true;
        std::string buf;
        char tmp[4096];
        while(!g_quit)
        {
            FD_ZERO(&rd);
            FD_SET(c, &rd);
            if(select(0, &rd, nullptr, nullptr, &tv) <= 0)
                continue;
            int n = recv(c, tmp, sizeof(tmp), 0);
            if(n <= 0)
                break;
            buf.append(tmp, n);
            size_t nl;
            while((nl = buf.find('\n')) != std::string::npos)
            {
                OnLine(buf.substr(0, nl));
                buf.erase(0, nl + 1);
            }
        }
        closesocket(c);
        g_connected = false;
        {
            std::lock_guard<std::mutex> lock(g_mx);
            MetaEngine::Reset(Now());
        }
        Say("game disconnected\n");
    }

    g_quit = true;
    render.join();
    closesocket(srv);
    WSACleanup();
    return 0;
}

/* ---- dinput8.dll pass-through ----------------------------------------------------- */

HMODULE RealDinput8()
{
    static HMODULE h = [] {
        char p[MAX_PATH]{};
        GetSystemDirectoryA(p, MAX_PATH); /* SysWOW64 for this 32-bit game */
        return LoadLibraryA((std::string(p) + "\\dinput8.dll").c_str());
    }();
    return h;
}

FARPROC Real(const char* name)
{
    HMODULE h = RealDinput8();
    return h ? GetProcAddress(h, name) : nullptr;
}

std::atomic<bool> g_started{false};

extern "C" HRESULT WINAPI Proxy_DirectInput8Create(HINSTANCE inst, DWORD ver, const GUID& riid, void** out, void* outer)
{
    using Fn = HRESULT(WINAPI*)(HINSTANCE, DWORD, const GUID&, void**, void*);
    const Fn fn = (Fn)Real("DirectInput8Create");
    return fn ? fn(inst, ver, riid, out, outer) : E_FAIL;
}
extern "C" HRESULT WINAPI Proxy_DllCanUnloadNow()
{
    using Fn = HRESULT(WINAPI*)();
    const Fn fn = (Fn)Real("DllCanUnloadNow");
    return fn ? fn() : S_FALSE;
}
extern "C" HRESULT WINAPI Proxy_DllGetClassObject(const GUID& clsid, const GUID& iid, void** out)
{
    using Fn = HRESULT(WINAPI*)(const GUID&, const GUID&, void**);
    const Fn fn = (Fn)Real("DllGetClassObject");
    return fn ? fn(clsid, iid, out) : E_FAIL;
}
extern "C" HRESULT WINAPI Proxy_DllRegisterServer()
{
    using Fn = HRESULT(WINAPI*)();
    const Fn fn = (Fn)Real("DllRegisterServer");
    return fn ? fn() : E_FAIL;
}
extern "C" HRESULT WINAPI Proxy_DllUnregisterServer()
{
    using Fn = HRESULT(WINAPI*)();
    const Fn fn = (Fn)Real("DllUnregisterServer");
    return fn ? fn() : E_FAIL;
}
extern "C" const void* WINAPI Proxy_GetdfDIJoystick()
{
    using Fn = const void*(WINAPI*)();
    const Fn fn = (Fn)Real("GetdfDIJoystick");
    return fn ? fn() : nullptr;
}

BOOL APIENTRY DllMain(HMODULE self, DWORD reason, LPVOID reserved)
{
    if(reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(self);
        /* only inside Metamorphabet: anything else loading this dinput8.dll just gets DirectInput */
        char p[MAX_PATH]{};
        GetModuleFileNameA(nullptr, p, MAX_PATH);
        const char* base = std::strrchr(p, '\\');
        base = base ? base + 1 : p;
        if(_stricmp(base, "Metamorphabet.exe") == 0 && !g_started.exchange(true))
            if(HANDLE t = CreateThread(nullptr, 0, ShimMain, nullptr, 0, nullptr))
                CloseHandle(t);
    }
    else if(reason == DLL_PROCESS_DETACH)
    {
        g_quit = true;
        if(!reserved) /* unloaded while the game runs on: a last best-effort goodbye */
            GwUdp::PushEndSession(kSource);
    }
    return TRUE;
}
