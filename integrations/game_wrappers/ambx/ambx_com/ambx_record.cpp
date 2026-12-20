// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Record mode of the amBX winmm.dll: for checking our amBX code 1:1 against
 * Philips' engine.
 *
 * Switched on by the file %LOCALAPPDATA%\OpenRGB\ambx\record.on. Then this
 * winmm.dll does not answer the game's amBX request: the game uses the installed
 * Philips amBX as if we were not there. We only watch Philips'
 * amBX_InterfacesCOM.dll talk to the engine (amBX_Service.exe): it does that
 * with mailslots (\\.\mailslot\amBX_<id>) through CreateFileA / WriteFile /
 * ReadFile, so its kernel32 imports are pointed at the functions below, which
 * pass every call on unchanged and save a copy.
 *
 * Saved to %LOCALAPPDATA%\OpenRGB\ambx\recordings\<exe>_<pid>_<time>.ambxrec:
 *   "AMBXREC1"
 *   records: u64 time (UTC FILETIME, GetSystemTimePreciseAsFileTime)
 *            u32 kind (1 open, 2 write, 3 read, 4 close, 5 mailslot made)
 *            u32 handle
 *            u32 result (bytes moved; for open/create the error code)
 *            u32 len, then len bytes (the data, or the name for open/create)
 * ambx_device_client --record writes kind 6 (one engine command to a device)
 * in the same format, so one tool can read both sides.
 */
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace
{
using FnCreateFileA = HANDLE(WINAPI*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using FnCreateMailslotA = HANDLE(WINAPI*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES);
using FnWriteFile = BOOL(WINAPI*)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED);
using FnReadFile = BOOL(WINAPI*)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
using FnCloseHandle = BOOL(WINAPI*)(HANDLE);

FnCreateFileA g_create = nullptr;
FnCreateMailslotA g_mailslot = nullptr;
FnWriteFile g_write = nullptr;
FnReadFile g_read = nullptr;
FnCloseHandle g_close = nullptr;

std::mutex g_mu;
HANDLE g_out = INVALID_HANDLE_VALUE;
wchar_t g_path[MAX_PATH]{};

/* Only handles Philips opened on a mailslot are saved; plain files are not. */
constexpr int kMaxSlots = 64;
HANDLE g_slots[kMaxSlots]{};

bool IsSlot(HANDLE h)
{
    for(HANDLE s : g_slots)
        if(s && s == h)
            return true;
    return false;
}

void AddSlot(HANDLE h)
{
    for(HANDLE& s : g_slots)
        if(!s)
        {
            s = h;
            return;
        }
}

void DropSlot(HANDLE h)
{
    for(HANDLE& s : g_slots)
        if(s == h)
            s = nullptr;
}

/* Opened on first use, not in DllMain. */
bool EnsureOut()
{
    if(g_out != INVALID_HANDLE_VALUE)
        return true;
    if(!g_path[0])
        return false;
    g_out = CreateFileW(g_path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if(g_out == INVALID_HANDLE_VALUE)
    {
        g_path[0] = 0;
        return false;
    }
    DWORD w = 0;
    WriteFile(g_out, "AMBXREC1", 8, &w, nullptr);
    return true;
}

void Save(std::uint32_t kind, HANDLE h, std::uint32_t result, const void* data, std::uint32_t len)
{
    FILETIME ft{};
    GetSystemTimePreciseAsFileTime(&ft);
    std::lock_guard<std::mutex> lk(g_mu);
    if(!EnsureOut())
        return;
    unsigned char head[24];
    std::memcpy(head, &ft, 8);
    const std::uint32_t hv = (std::uint32_t)(std::uintptr_t)h;
    std::memcpy(head + 8, &kind, 4);
    std::memcpy(head + 12, &hv, 4);
    std::memcpy(head + 16, &result, 4);
    std::memcpy(head + 20, &len, 4);
    DWORD w = 0;
    WriteFile(g_out, head, sizeof(head), &w, nullptr);
    if(len)
        WriteFile(g_out, data, len, &w, nullptr);
    FlushFileBuffers(g_out); /* the game may be killed; keep what we have */
}

bool IsMailslotName(LPCSTR name)
{
    return name && _strnicmp(name, "\\\\.\\mailslot\\", 13) == 0;
}

HANDLE WINAPI Rec_CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp,
                              DWORD flags, HANDLE tmpl)
{
    HANDLE h = g_create(name, access, share, sa, disp, flags, tmpl);
    const DWORD err = GetLastError();
    if(IsMailslotName(name))
    {
        if(h != INVALID_HANDLE_VALUE)
        {
            std::lock_guard<std::mutex> lk(g_mu);
            AddSlot(h);
        }
        Save(1, h, h == INVALID_HANDLE_VALUE ? err : 0, name, (std::uint32_t)std::strlen(name));
    }
    SetLastError(err);
    return h;
}

HANDLE WINAPI Rec_CreateMailslotA(LPCSTR name, DWORD max_msg, DWORD timeout, LPSECURITY_ATTRIBUTES sa)
{
    HANDLE h = g_mailslot(name, max_msg, timeout, sa);
    const DWORD err = GetLastError();
    if(h != INVALID_HANDLE_VALUE)
    {
        std::lock_guard<std::mutex> lk(g_mu);
        AddSlot(h);
    }
    Save(5, h, h == INVALID_HANDLE_VALUE ? err : 0, name ? name : "", name ? (std::uint32_t)std::strlen(name) : 0);
    SetLastError(err);
    return h;
}

BOOL WINAPI Rec_WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD done, LPOVERLAPPED ov)
{
    DWORD local = 0;
    if(!done && !ov)
        done = &local;
    const BOOL ok = g_write(h, buf, n, done, ov);
    const DWORD err = GetLastError();
    bool slot;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        slot = IsSlot(h);
    }
    if(slot)
        Save(2, h, ok ? (done ? *done : n) : 0xFFFFFFFFu, buf, n);
    SetLastError(err);
    return ok;
}

BOOL WINAPI Rec_ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD done, LPOVERLAPPED ov)
{
    DWORD local = 0;
    if(!done && !ov)
        done = &local;
    const BOOL ok = g_read(h, buf, n, done, ov);
    const DWORD err = GetLastError();
    bool slot;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        slot = IsSlot(h);
    }
    if(slot && ok && done && *done)
        Save(3, h, *done, buf, *done);
    SetLastError(err);
    return ok;
}

BOOL WINAPI Rec_CloseHandle(HANDLE h)
{
    bool slot;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        slot = IsSlot(h);
        if(slot)
            DropSlot(h);
    }
    const BOOL ok = g_close(h);
    const DWORD err = GetLastError();
    if(slot)
        Save(4, h, ok ? 0 : err, nullptr, 0);
    SetLastError(err);
    return ok;
}

void* HookFor(const char* fn)
{
    if(std::strcmp(fn, "CreateFileA") == 0)
        return (void*)&Rec_CreateFileA;
    if(std::strcmp(fn, "CreateMailslotA") == 0)
        return (void*)&Rec_CreateMailslotA;
    if(std::strcmp(fn, "WriteFile") == 0)
        return (void*)&Rec_WriteFile;
    if(std::strcmp(fn, "ReadFile") == 0)
        return (void*)&Rec_ReadFile;
    if(std::strcmp(fn, "CloseHandle") == 0)
        return (void*)&Rec_CloseHandle;
    return nullptr;
}

/* Philips' COM DLL, whatever file name it was loaded under. */
bool IsPhilipsCom(HMODULE m)
{
    char path[MAX_PATH]{};
    if(!GetModuleFileNameA(m, path, MAX_PATH))
        return false;
    const char* base = std::strrchr(path, '\\');
    base = base ? base + 1 : path;
    return _strnicmp(base, "amBX_InterfacesCOM", 18) == 0;
}

void PatchPhilips(HMODULE module)
{
    auto* base = reinterpret_cast<std::uint8_t*>(module);
    __try
    {
        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
        if(dos->e_magic != IMAGE_DOS_SIGNATURE)
            return;
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
        const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if(!dir.VirtualAddress)
            return;
        for(auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp)
        {
            if(_stricmp(reinterpret_cast<const char*>(base + imp->Name), "KERNEL32.dll") != 0)
                continue;
            if(!imp->OriginalFirstThunk)
                continue;
            auto* thunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->FirstThunk);
            auto* orig = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->OriginalFirstThunk);
            for(; orig->u1.AddressOfData; ++orig, ++thunk)
            {
                if(IMAGE_SNAP_BY_ORDINAL(orig->u1.Ordinal))
                    continue;
                const char* fn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + orig->u1.AddressOfData)->Name;
                void* hook = HookFor(fn);
                if(!hook || thunk->u1.Function == reinterpret_cast<ULONG_PTR>(hook))
                    continue;
                DWORD old = 0;
                if(VirtualProtect(&thunk->u1.Function, sizeof(ULONG_PTR), PAGE_READWRITE, &old))
                {
                    thunk->u1.Function = reinterpret_cast<ULONG_PTR>(hook);
                    VirtualProtect(&thunk->u1.Function, sizeof(ULONG_PTR), old, &old);
                }
            }
        }
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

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

VOID CALLBACK OnLoad(ULONG reason, const LdrLoadedData* data, PVOID)
{
    if(reason == 1 && data && data->dll_base && IsPhilipsCom(static_cast<HMODULE>(data->dll_base)))
        PatchPhilips(static_cast<HMODULE>(data->dll_base));
}
} // namespace

/** True when record.on exists. Kernel32 file attributes only: safe in DllMain. */
bool AmbxRecordWanted()
{
    wchar_t p[MAX_PATH]{};
    if(!GetEnvironmentVariableW(L"LOCALAPPDATA", p, MAX_PATH))
        return false;
    wcscat_s(p, L"\\OpenRGB\\ambx\\record.on");
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

/** Called from DllMain instead of the COM hooks. Memory work only; the file is
 *  created on the first saved message. */
void AmbxRecordAttach(const char* exe_base)
{
    HMODULE k = GetModuleHandleW(L"kernel32.dll");
    g_create = reinterpret_cast<FnCreateFileA>(GetProcAddress(k, "CreateFileA"));
    g_mailslot = reinterpret_cast<FnCreateMailslotA>(GetProcAddress(k, "CreateMailslotA"));
    g_write = reinterpret_cast<FnWriteFile>(GetProcAddress(k, "WriteFile"));
    g_read = reinterpret_cast<FnReadFile>(GetProcAddress(k, "ReadFile"));
    g_close = reinterpret_cast<FnCloseHandle>(GetProcAddress(k, "CloseHandle"));

    wchar_t dir[MAX_PATH]{};
    if(GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH))
    {
        wcscat_s(dir, L"\\OpenRGB\\ambx\\recordings");
        CreateDirectoryW(dir, nullptr);
        SYSTEMTIME st{};
        GetLocalTime(&st);
        swprintf_s(g_path, L"%s\\%hs_%lu_%04u%02u%02u_%02u%02u%02u.ambxrec", dir, exe_base,
                   (unsigned long)GetCurrentProcessId(), st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                   st.wSecond);
    }

    /* Philips' COM may already be loaded (rare), else it arrives with the game's
     * CoCreateInstance. */
    if(HMODULE h = GetModuleHandleW(L"amBX_InterfacesCOM.dll"))
        PatchPhilips(h);
    auto reg = reinterpret_cast<FnLdrRegister>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"));
    PVOID cookie = nullptr;
    if(reg)
        reg(0, &OnLoad, nullptr, &cookie);
}
