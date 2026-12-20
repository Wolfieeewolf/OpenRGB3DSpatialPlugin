// SPDX-License-Identifier: GPL-2.0-or-later
// Drop-in Gaming FXGen FxMeanColor.dll — mean-color → GW01 (optionally forward Philips).

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "soft_emit.h"

#include <cstring>
#include <string>

namespace
{

HMODULE g_philips = nullptr;

using FnOnInit = int(__cdecl*)(void*);
using FnOnFrame = int(__cdecl*)(void*);
using FnEnum = int(__cdecl*)(void*);
using FnSelect = int(__cdecl*)(void*);

FnOnInit g_on_init = nullptr;
FnOnFrame g_on_frame = nullptr;
FnEnum g_enum_apps = nullptr;
FnEnum g_enum_profiles = nullptr;
FnSelect g_select = nullptr;

void LoadPhilips()
{
    if(g_philips)
        return;
    wchar_t local[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    std::wstring path = local;
    path += L"\\OpenRGB\\ambx\\FxMeanColor.dll.philips.dll";
    g_philips = LoadLibraryW(path.c_str());
    if(!g_philips)
        return;
    g_on_init = (FnOnInit)GetProcAddress(g_philips, "onInitialize");
    g_on_frame = (FnOnFrame)GetProcAddress(g_philips, "onFrame");
    g_enum_apps = (FnEnum)GetProcAddress(g_philips, "enumerateSupportedApplications");
    g_enum_profiles = (FnEnum)GetProcAddress(g_philips, "enumerateSupportedProfiles");
    g_select = (FnSelect)GetProcAddress(g_philips, "selectProfile");
}

} // namespace

extern "C" {

__declspec(dllexport) int __cdecl onInitialize(void* ctx)
{
    LoadPhilips();
    /* No background screen wash — only emit from onFrame while FXGen is driving. */
    return g_on_init ? g_on_init(ctx) : 0;
}

__declspec(dllexport) int __cdecl onFrame(void* ctx)
{
    SoftEmit::EmitForegroundMeanColor(false);
    return g_on_frame ? g_on_frame(ctx) : 0;
}

__declspec(dllexport) int __cdecl enumerateSupportedApplications(void* ctx)
{
    LoadPhilips();
    return g_enum_apps ? g_enum_apps(ctx) : 0;
}

__declspec(dllexport) int __cdecl enumerateSupportedProfiles(void* ctx)
{
    LoadPhilips();
    return g_enum_profiles ? g_enum_profiles(ctx) : 0;
}

__declspec(dllexport) int __cdecl selectProfile(void* ctx)
{
    LoadPhilips();
    return g_select ? g_select(ctx) : 0;
}

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID)
{
    if(reason == DLL_PROCESS_DETACH)
    {
        if(g_philips)
        {
            FreeLibrary(g_philips);
            g_philips = nullptr;
        }
    }
    return TRUE;
}

} // extern "C"
