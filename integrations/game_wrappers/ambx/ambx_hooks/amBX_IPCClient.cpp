// SPDX-License-Identifier: GPL-2.0-or-later
// Proxy for System\amBX_IPCClient.dll — forward CreateClient/CreateServer via .def
// aliases. Do NOT start SoftEmit screen-wash here (overwrote real amBX feeds).

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>

namespace
{
HMODULE g_philips = nullptr;

void LoadPhilips()
{
    if(g_philips)
        return;
    wchar_t local[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    std::wstring path = local;
    path += L"\\OpenRGB\\ambx\\amBX_IPCClient.dll.philips.dll";
    g_philips = LoadLibraryW(path.c_str());
    if(!g_philips)
        g_philips = LoadLibraryW(L"C:\\Program Files (x86)\\amBX\\System\\amBX_IPCClient.dll.openrgb.bak");
}
} // namespace

extern "C" {

__declspec(dllexport) void* __cdecl AmbxCreateClient()
{
    LoadPhilips();
    if(!g_philips)
        return nullptr;
    auto* fn = GetProcAddress(g_philips, "?CreateClient@IIPComms@@SAPAV1@XZ");
    using Fn = void*(__cdecl*)();
    return fn ? ((Fn)fn)() : nullptr;
}

__declspec(dllexport) void* __cdecl AmbxCreateServer()
{
    LoadPhilips();
    if(!g_philips)
        return nullptr;
    auto* fn = GetProcAddress(g_philips, "?CreateServer@IIPComms@@SAPAV1@XZ");
    using Fn = void*(__cdecl*)();
    return fn ? ((Fn)fn)() : nullptr;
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
