// SPDX-License-Identifier: GPL-2.0-or-later
// Generic Gaming FXGen interceptor / WMP / IPC proxy:
// load *.philips.dll from %LOCALAPPDATA%\OpenRGB\ambx\, forward GetProcAddress,
// and run SoftEmit background mean-color so GW01 always receives a feed.
//
// Compile once per target with -DAMBX_HOOK_DLL_NAME=L"Dx9Interceptor.dll"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "soft_emit.h"

#include <string>

#ifndef AMBX_HOOK_DLL_NAME
#define AMBX_HOOK_DLL_NAME L"Dx9Interceptor.dll"
#endif

#ifndef AMBX_HOOK_DESKTOP
#define AMBX_HOOK_DESKTOP 0
#endif

namespace
{
HMODULE g_philips = nullptr;
HMODULE g_self = nullptr;

void LoadPhilips()
{
    if(g_philips)
        return;
    wchar_t local[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    std::wstring path = local;
    path += L"\\OpenRGB\\ambx\\";
    path += AMBX_HOOK_DLL_NAME;
    path += L".philips.dll";
    g_philips = LoadLibraryW(path.c_str());
}
} // namespace

extern "C" BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID)
{
    if(reason == DLL_PROCESS_ATTACH)
    {
        g_self = mod;
        DisableThreadLibraryCalls(mod);
        LoadPhilips();
        /* No SoftEmit background wash — AppMgr keeps interceptors loaded and
           overwrote COM / soft game feeds. Soft plane = ambx_soft_capture. */
    }
    else if(reason == DLL_PROCESS_DETACH)
    {
        if(g_philips)
        {
            FreeLibrary(g_philips);
            g_philips = nullptr;
        }
    }
    return TRUE;
}

/* Philips originals are GetProcAddress'd by basename from the aside copy; our
 * DllMain already LoadLibrary's them so any unresolved forward can use:
 * GetProcAddress(philips, name). SoftEmit covers the OpenRGB path. */
