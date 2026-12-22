// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * winmm.dll build of the amBX wrapper: one file beside the game exe.
 *
 * Every amBX-era game and demo loads winmm.dll from its own folder at start-up.
 * All 193 winmm functions jump straight on to Windows' real winmm.dll
 * (winmm_stubs.cpp, generated). The game's request for the amBX class
 * (CoCreateInstance / CoCreateInstanceEx / CoGetClassObject, from the exe or any
 * DLL it loads later, e.g. Flash helpers unpacked to %TEMP%) is answered here,
 * from the amBX code linked into this same file. No registry, no Philips
 * install, no admin: works the same whether or not Philips amBX is installed.
 */
#include <windows.h>
#include <objbase.h>
#include <psapi.h>

#include "../../common/gw_capture_log.h"
#include "ambx_framehook.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <intrin.h>

/* The COM server entry point of the amBX code (renamed in this build). */
extern "C" HRESULT STDAPICALLTYPE AmbxCom_DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv);

/* winmm_stubs.cpp */
extern "C" void* g_winmm_tab[];
extern "C" const char* const g_winmm_names[];

namespace
{
/* {8C779023-BD0E-43A0-A876-C4A54E0A7D5C} Philips CamBXCOM */
const CLSID kClsidCamBXCOM = {0x8C779023, 0xBD0E, 0x43A0, {0xA8, 0x76, 0xC4, 0xA5, 0x4E, 0x0A, 0x7D, 0x5C}};

HMODULE g_self = nullptr;

/* ---------------------------------------------------------------- winmm */

HMODULE RealWinmm()
{
    static HMODULE s_h = nullptr;
    if(s_h)
        return s_h;
    wchar_t path[MAX_PATH]{};
    const UINT n = GetSystemDirectoryW(path, MAX_PATH); /* SysWOW64 for a 32-bit game */
    if(n == 0 || n + 11 >= MAX_PATH)
        return nullptr;
    wcscat_s(path, L"\\winmm.dll");
    s_h = LoadLibraryW(path);
    return s_h;
}

/* --------------------------------------------------------------- logging */

#ifdef GW_DEV_LOG
/* Notes gathered where file writes are not allowed (DllMain / loader callbacks),
 * written on the first call that may log. */
char g_attach_note[192] = "not attached";
std::atomic<bool> g_attach_logged{false};
std::atomic<long> g_patched_modules{0};

void LogAttachOnce()
{
    if(g_attach_logged.exchange(true))
        return;
    GW_CAPTURE(BeginSession());
    GW_LOG("proxy.attach", "%s; modules patched=%ld", g_attach_note, g_patched_modules.load());
}

void LogServed(const char* how, HRESULT hr, void* ret_addr)
{
    LogAttachOnce();
    char mod[MAX_PATH] = "?";
    HMODULE caller = nullptr;
    if(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          static_cast<const char*>(ret_addr), &caller))
    {
        char full[MAX_PATH]{};
        if(GetModuleFileNameA(caller, full, MAX_PATH))
        {
            const char* b = std::strrchr(full, '\\');
            std::snprintf(mod, sizeof(mod), "%s", b ? b + 1 : full);
        }
    }
    char d[MAX_PATH + 96];
    std::snprintf(d, sizeof(d), "amBX served in-process via %s from %s hr=%08lX", how, mod, (unsigned long)hr);
    GW_CAPTURE(BeginSession());
    GW_CAPTURE(LogApi("proxy.cocreate", d));
}
#endif

/** Our amBX objects were handed out: the game has amBX of its own. */
void Served([[maybe_unused]] const char* how, HRESULT hr, [[maybe_unused]] void* ret_addr)
{
#ifdef GW_DEV_LOG
    LogServed(how, hr, ret_addr);
#endif
    if(SUCCEEDED(hr))
        AmbxFrameHook::NoteAmbxOpened();
}

/* ------------------------------------------------------------ COM hooks */

using FnCoCreateInstance = HRESULT(WINAPI*)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID*);
using FnCoCreateInstanceEx = HRESULT(WINAPI*)(REFCLSID, IUnknown*, DWORD, COSERVERINFO*, DWORD, MULTI_QI*);
using FnCoGetClassObject = HRESULT(WINAPI*)(REFCLSID, DWORD, LPVOID, REFIID, LPVOID*);

FnCoCreateInstance g_real_cci = nullptr;
FnCoCreateInstanceEx g_real_ccie = nullptr;
FnCoGetClassObject g_real_cgco = nullptr;

void ResolveCom();

HRESULT CreateOurs(IUnknown* outer, REFIID riid, void** ppv)
{
    IClassFactory* cf = nullptr;
    HRESULT hr = AmbxCom_DllGetClassObject(kClsidCamBXCOM, IID_IClassFactory, reinterpret_cast<void**>(&cf));
    if(SUCCEEDED(hr) && cf)
    {
        hr = cf->CreateInstance(outer, riid, ppv);
        cf->Release();
    }
    return hr;
}

HRESULT WINAPI Hook_CoCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD ctx, REFIID riid, LPVOID* ppv)
{
    if(ppv && IsEqualCLSID(clsid, kClsidCamBXCOM))
    {
        const HRESULT hr = CreateOurs(outer, riid, ppv);
        Served("CoCreateInstance", hr, _ReturnAddress());
        return hr;
    }
    ResolveCom();
    return g_real_cci ? g_real_cci(clsid, outer, ctx, riid, ppv) : REGDB_E_CLASSNOTREG;
}

HRESULT WINAPI Hook_CoCreateInstanceEx(REFCLSID clsid, IUnknown* outer, DWORD ctx, COSERVERINFO* server,
                                       DWORD count, MULTI_QI* results)
{
    if(results && count && IsEqualCLSID(clsid, kClsidCamBXCOM))
    {
        IUnknown* unk = nullptr;
        HRESULT hr = CreateOurs(outer, IID_IUnknown, reinterpret_cast<void**>(&unk));
        DWORD got = 0;
        for(DWORD i = 0; i < count; ++i)
        {
            results[i].pItf = nullptr;
            results[i].hr = unk ? unk->QueryInterface(*results[i].pIID, reinterpret_cast<void**>(&results[i].pItf))
                                : hr;
            if(SUCCEEDED(results[i].hr))
                ++got;
        }
        if(unk)
            unk->Release();
        hr = FAILED(hr) ? hr : got == count ? S_OK : got ? CO_S_NOTALLINTERFACES : E_NOINTERFACE;
        Served("CoCreateInstanceEx", hr, _ReturnAddress());
        return hr;
    }
    ResolveCom();
    return g_real_ccie ? g_real_ccie(clsid, outer, ctx, server, count, results) : REGDB_E_CLASSNOTREG;
}

HRESULT WINAPI Hook_CoGetClassObject(REFCLSID clsid, DWORD ctx, LPVOID server, REFIID riid, LPVOID* ppv)
{
    if(ppv && IsEqualCLSID(clsid, kClsidCamBXCOM))
    {
        const HRESULT hr = AmbxCom_DllGetClassObject(clsid, riid, ppv);
        Served("CoGetClassObject", hr, _ReturnAddress());
        return hr;
    }
    ResolveCom();
    return g_real_cgco ? g_real_cgco(clsid, ctx, server, riid, ppv) : REGDB_E_CLASSNOTREG;
}

/* ------------------------------------------------------- import patching */

bool IsComImportName(const char* mod)
{
    return _stricmp(mod, "ole32.dll") == 0 || _stricmp(mod, "combase.dll") == 0
           || _strnicmp(mod, "api-ms-win-core-com-l1-1-", 25) == 0;
}

bool SkipModule(HMODULE m)
{
    if(!m || m == g_self)
        return true;
    char full[MAX_PATH]{};
    if(!GetModuleFileNameA(m, full, MAX_PATH))
        return true;
    const char* b = std::strrchr(full, '\\');
    b = b ? b + 1 : full;
    return _stricmp(b, "ole32.dll") == 0 || _stricmp(b, "combase.dll") == 0;
}

void SetThunk(ULONG_PTR* slot, void* value)
{
    DWORD old = 0;
    if(VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old))
    {
        *slot = reinterpret_cast<ULONG_PTR>(value);
        VirtualProtect(slot, sizeof(*slot), old, &old);
    }
}

/* The real COM entry points, as an import table holds them once bound
 * (ole32 forwards to combase, so both modules' addresses are listed). */
struct RealCom
{
    void* addr[6] = {};
    void* hook[6] = {};
};
RealCom g_real_addrs;

void FillRealComAddrs()
{
    const char* names[3] = {"CoCreateInstance", "CoCreateInstanceEx", "CoGetClassObject"};
    void* hooks[3] = {(void*)&Hook_CoCreateInstance, (void*)&Hook_CoCreateInstanceEx, (void*)&Hook_CoGetClassObject};
    const wchar_t* mods[2] = {L"ole32.dll", L"combase.dll"};
    int n = 0;
    for(const wchar_t* m : mods)
        if(HMODULE h = GetModuleHandleW(m))
            for(int i = 0; i < 3; ++i)
                if(void* a = reinterpret_cast<void*>(GetProcAddress(h, names[i])))
                {
                    g_real_addrs.addr[n] = a;
                    g_real_addrs.hook[n] = hooks[i];
                    ++n;
                }
}

/** Find Windows' own COM functions once ole32 is in the game: at the start for every
 *  amBX title, later (or never) for others. Memory work only, no LoadLibrary. */
void ResolveCom()
{
    if(g_real_cci && g_real_ccie && g_real_cgco)
        return;
    HMODULE ole = GetModuleHandleW(L"ole32.dll");
    if(!ole)
        return;
    g_real_cci = reinterpret_cast<FnCoCreateInstance>(GetProcAddress(ole, "CoCreateInstance"));
    g_real_ccie = reinterpret_cast<FnCoCreateInstanceEx>(GetProcAddress(ole, "CoCreateInstanceEx"));
    g_real_cgco = reinterpret_cast<FnCoGetClassObject>(GetProcAddress(ole, "CoGetClassObject"));
    FillRealComAddrs();
}

void* HookByName(const char* fn)
{
    if(std::strcmp(fn, "CoCreateInstance") == 0)
        return (void*)&Hook_CoCreateInstance;
    if(std::strcmp(fn, "CoCreateInstanceEx") == 0)
        return (void*)&Hook_CoCreateInstanceEx;
    if(std::strcmp(fn, "CoGetClassObject") == 0)
        return (void*)&Hook_CoGetClassObject;
    return nullptr;
}

void* HookByAddress(ULONG_PTR fn)
{
    for(int i = 0; i < 6; ++i)
        if(g_real_addrs.addr[i] && reinterpret_cast<ULONG_PTR>(g_real_addrs.addr[i]) == fn)
            return g_real_addrs.hook[i];
    return nullptr;
}

/* Modules under the Windows folder keep their own imports: the game's drawing
 * calls come from the game's own modules (or a proxy such as DXVK beside it). */
bool IsWindowsModule(HMODULE m)
{
    char full[MAX_PATH]{}, win[MAX_PATH]{};
    const UINT wn = GetSystemWindowsDirectoryA(win, MAX_PATH);
    if(!wn || wn >= MAX_PATH || !GetModuleFileNameA(m, full, MAX_PATH))
        return true;
    return _strnicmp(full, win, wn) == 0 && (full[wn] == '\\' || full[wn] == '/');
}

/** Point this module's COM (and drawing) imports at our hooks; true when it changed
 *  something. Plain memory work only, so it is safe under the loader lock (DllMain,
 *  load notifications). Old or packed executables may have no import name list
 *  (OriginalFirstThunk = 0): there the slots already hold live addresses, so match
 *  those against the real functions instead. Any RVA outside the image is ignored. */
bool PatchModuleUnsafe(HMODULE module)
{
    auto* base = reinterpret_cast<std::uint8_t*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if(dos->e_magic != IMAGE_DOS_SIGNATURE)
        return false;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if(nt->Signature != IMAGE_NT_SIGNATURE)
        return false;
    const DWORD image_size = nt->OptionalHeader.SizeOfImage;
    auto in_image = [&](ULONG_PTR rva) { return rva != 0 && rva < image_size; };
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if(!in_image(dir.VirtualAddress) || !dir.Size)
        return false;
    bool any = false;
    const bool frame_hooks = AmbxFrameHook::Enabled() && !IsWindowsModule(module);
    for(auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp)
    {
        if(!in_image(imp->Name) || !in_image(imp->FirstThunk))
            continue;
        const char* dll = reinterpret_cast<const char*>(base + imp->Name);
        if(!IsComImportName(dll))
        {
            if(!frame_hooks)
                continue;
            /* Drawing / loader imports for the game-frame base light. */
            auto* thunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->FirstThunk);
            const bool have_names = in_image(imp->OriginalFirstThunk);
            auto* orig = have_names ? reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->OriginalFirstThunk) : nullptr;
            for(; thunk->u1.Function; ++thunk)
            {
                const char* fn = nullptr;
                if(have_names)
                {
                    const ULONG_PTR ad = orig->u1.AddressOfData;
                    if(!ad)
                        break;
                    if(!IMAGE_SNAP_BY_ORDINAL(orig->u1.Ordinal) && in_image(ad))
                        fn = reinterpret_cast<const char*>(reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + ad)->Name);
                    ++orig;
                    /* By number: XInput is usually linked so; ForImport goes by address. */
                    if(!fn && _strnicmp(dll, "xinput", 6) != 0)
                        continue;
                }
                if(void* hook = AmbxFrameHook::ForImport(dll, fn, thunk->u1.Function))
                {
                    SetThunk(&thunk->u1.Function, hook);
                    any = true;
                }
            }
            continue;
        }
        auto* thunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->FirstThunk);
        const bool have_names = in_image(imp->OriginalFirstThunk);
        auto* orig = have_names ? reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->OriginalFirstThunk) : nullptr;
        for(; thunk->u1.Function; ++thunk)
        {
            void* hook = nullptr;
            if(have_names)
            {
                const ULONG_PTR ad = orig->u1.AddressOfData;
                if(!ad)
                    break;
                if(!IMAGE_SNAP_BY_ORDINAL(orig->u1.Ordinal) && in_image(ad))
                    hook = HookByName(reinterpret_cast<const char*>(
                        reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + ad)->Name));
                ++orig;
            }
            if(!hook)
                hook = HookByAddress(thunk->u1.Function);
            if(hook && thunk->u1.Function != reinterpret_cast<ULONG_PTR>(hook))
            {
                SetThunk(&thunk->u1.Function, hook);
                any = true;
            }
        }
    }
    return any;
}

void PatchModule(HMODULE module)
{
    if(SkipModule(module))
        return;
    bool any = false;
    __try
    {
        any = PatchModuleUnsafe(module);
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        any = false; /* unreadable import table: leave this module alone */
    }
#ifdef GW_DEV_LOG
    if(any)
        ++g_patched_modules;
#endif
}

void PatchLoadedModules()
{
    HMODULE mods[512];
    DWORD bytes = 0;
    if(!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &bytes))
        return;
    const DWORD n = bytes / sizeof(HMODULE);
    for(DWORD i = 0; i < n && i < 512; ++i)
        PatchModule(mods[i]);
}

/* DLLs loaded later (Flash helpers unpacked to %TEMP%, video filters…). */
struct LdrLoadedData
{
    ULONG flags;
    const void* full_name;
    const void* base_name;
    void* dll_base;
    ULONG size;
};
using LdrNotifyFn = VOID(CALLBACK*)(ULONG reason, const LdrLoadedData* data, PVOID ctx);
using FnLdrRegister = LONG(NTAPI*)(ULONG flags, LdrNotifyFn fn, PVOID ctx, PVOID* cookie);

VOID CALLBACK OnDllNotify(ULONG reason, const LdrLoadedData* data, PVOID)
{
    constexpr ULONG kLoaded = 1;
    if(reason != kLoaded || !data || !data->dll_base)
        return;
    ResolveCom();
    PatchModule(static_cast<HMODULE>(data->dll_base));
}

bool WatchDllLoads()
{
    auto reg = reinterpret_cast<FnLdrRegister>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"));
    PVOID cookie = nullptr;
    return reg && reg(0, &OnDllNotify, nullptr, &cookie) >= 0;
}
} // namespace

/* Called by a winmm stub the first time that export is used. */
extern "C" void* __stdcall WinmmResolve(int idx)
{
    void* p = nullptr;
    if(HMODULE h = RealWinmm())
        p = reinterpret_cast<void*>(GetProcAddress(h, g_winmm_names[idx]));
    if(!p)
    {
        /* Never happens with a real Windows winmm; fail loudly instead of
         * jumping to null with a bad stack. */
        char m[160];
        std::snprintf(m, sizeof(m), "OpenRGB winmm.dll: Windows winmm export #%d is missing.", idx);
        MessageBoxA(nullptr, m, "OpenRGB amBX", MB_ICONERROR);
        ExitProcess(1);
    }
    g_winmm_tab[idx] = p;
    return p;
}

/** Called from DllMain (process attach), before the amBX code reads its settings.
 *  Only kernel32 / ntdll memory work here: no file writes, no LoadLibrary. */
void AmbxProxyAttach(HMODULE self)
{
    g_self = self;
    AmbxFrameHook::Attach(self);
    char exe[MAX_PATH]{};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    const char* base = std::strrchr(exe, '\\');
    base = base ? base + 1 : exe;

    /* HH's own path, as the old launchers set it. */
    if(_stricmp(base, "biahh.exe") == 0 && !std::getenv("OPENRGB_AMBX_BIAHH"))
        _putenv_s("OPENRGB_AMBX_BIAHH", exe);

    ResolveCom();
    PatchLoadedModules();
    [[maybe_unused]] const bool watching = WatchDllLoads();
#ifdef GW_DEV_LOG
    std::snprintf(g_attach_note, sizeof(g_attach_note), "winmm proxy in %s (%d-bit): COM %s, watching later DLLs=%s",
                  base, (int)sizeof(void*) * 8, g_real_cci ? "hooked" : "not loaded yet", watching ? "yes" : "no");
#endif
}
