// SPDX-License-Identifier: GPL-2.0-or-later
// Session supervisor: catalogued game → vendor helpers; exit → soft kill + pkt 13.
// DLL shims stay pre-installed; this owns helpers + exclusive session clear only.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>

#include "../gw_sdk_client.h"

#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace
{

enum class Vendor
{
    None = 0,
    Chroma,
    Ambx,
    Logitech,
    Lightfx,
    Icue,
    Msi,
};

enum class Helper
{
    None = 0,
    SoftDesktop,
    SoftMeter,
    Com, /* CamBXCOM — no soft spawn; documentary for catalog */
};

struct CatalogEntry
{
    std::wstring exe_lower;
    Vendor vendor = Vendor::None;
    Helper helper = Helper::None;
};

struct ActiveSession
{
    std::wstring exe_lower;
    Vendor vendor = Vendor::None;
    Helper helper = Helper::None;
};

std::vector<CatalogEntry> g_catalog;
ActiveSession g_active;
std::string g_soft_args;
FILE* g_log = nullptr;

void Log(const char* fmt, ...)
{
    if(!g_log)
        return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    std::fprintf(g_log, "%02u:%02u:%02u ", st.wHour, st.wMinute, st.wSecond);
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(g_log, fmt, ap);
    va_end(ap);
    std::fputc('\n', g_log);
    std::fflush(g_log);
}

std::wstring ToLower(std::wstring s)
{
    for(auto& c : s)
        c = (wchar_t)towlower(c);
    return s;
}

std::string Narrow(const std::wstring& w)
{
    if(w.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if(n <= 0)
        return {};
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring LocalAppData()
{
    wchar_t local[MAX_PATH]{};
    if(GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0)
        return {};
    return local;
}

std::wstring SoftCapturePath()
{
    const std::wstring local = LocalAppData();
    if(local.empty())
        return {};
    return local + L"\\OpenRGB\\ambx\\ambx_soft_capture.exe";
}

std::wstring CatalogPathBesideExe()
{
    wchar_t mod[MAX_PATH]{};
    if(GetModuleFileNameW(nullptr, mod, MAX_PATH) == 0)
        return {};
    std::wstring path(mod);
    const size_t slash = path.find_last_of(L"\\/");
    if(slash == std::wstring::npos)
        return {};
    return path.substr(0, slash + 1) + L"gw_session_catalog.txt";
}

std::wstring CatalogPathLocal()
{
    const std::wstring local = LocalAppData();
    if(local.empty())
        return {};
    return local + L"\\OpenRGB\\game_wrappers\\gw_session_catalog.txt";
}

Vendor ParseVendor(const std::string& s)
{
    if(s == "chroma")
        return Vendor::Chroma;
    if(s == "ambx")
        return Vendor::Ambx;
    if(s == "logitech" || s == "logi")
        return Vendor::Logitech;
    if(s == "lightfx" || s == "lfx")
        return Vendor::Lightfx;
    if(s == "icue" || s == "cgsdk" || s == "cg")
        return Vendor::Icue;
    if(s == "msi" || s == "ambient" || s == "ambientlink")
        return Vendor::Msi;
    return Vendor::None;
}

Helper ParseHelper(const std::string& s)
{
    if(s == "soft_desktop")
        return Helper::SoftDesktop;
    if(s == "soft_meter")
        return Helper::SoftMeter;
    if(s == "com")
        return Helper::Com;
    return Helper::None;
}

const char* SoftArgsFor(Helper h)
{
    switch(h)
    {
        case Helper::SoftDesktop:
            return "--desktop --fps 12";
        case Helper::SoftMeter:
            return "--meter --fps 20";
        default:
            return nullptr;
    }
}

const char* VendorName(Vendor v)
{
    switch(v)
    {
        case Vendor::Chroma:
            return "chroma";
        case Vendor::Ambx:
            return "ambx";
        case Vendor::Logitech:
            return "logitech";
        case Vendor::Lightfx:
            return "lightfx";
        case Vendor::Icue:
            return "icue";
        case Vendor::Msi:
            return "msi";
        default:
            return "none";
    }
}

bool LoadCatalogFile(const std::wstring& path, std::vector<CatalogEntry>& out)
{
    if(path.empty())
        return false;
    std::ifstream in(Narrow(path));
    if(!in)
        return false;

    std::string line;
    while(std::getline(in, line))
    {
        while(!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
            line.pop_back();
        if(line.empty() || line[0] == '#')
            continue;

        std::string exe, vendor, helper;
        size_t a = 0;
        size_t b = line.find('\t');
        if(b == std::string::npos)
        {
            /* also allow spaces as separators for hand edits */
            b = line.find_first_of(" \t");
        }
        if(b == std::string::npos)
            continue;
        exe = line.substr(0, b);
        a = line.find_first_not_of(" \t", b);
        if(a == std::string::npos)
            continue;
        b = line.find_first_of(" \t", a);
        vendor = (b == std::string::npos) ? line.substr(a) : line.substr(a, b - a);
        if(b != std::string::npos)
        {
            a = line.find_first_not_of(" \t", b);
            if(a != std::string::npos)
            {
                b = line.find_first_of(" \t", a);
                helper = (b == std::string::npos) ? line.substr(a) : line.substr(a, b - a);
            }
        }
        if(helper.empty())
            helper = "none";

        for(char& c : exe)
            c = (char)tolower((unsigned char)c);
        for(char& c : vendor)
            c = (char)tolower((unsigned char)c);
        for(char& c : helper)
            c = (char)tolower((unsigned char)c);

        CatalogEntry e;
        e.exe_lower.assign(exe.begin(), exe.end());
        e.vendor = ParseVendor(vendor);
        e.helper = ParseHelper(helper);
        if(e.exe_lower.empty() || e.vendor == Vendor::None)
            continue;
        out.push_back(e);
    }
    return !out.empty();
}

void LoadCatalog()
{
    g_catalog.clear();
    const std::wstring candidates[] = {
        CatalogPathLocal(),
        CatalogPathBesideExe(),
    };
    for(const auto& p : candidates)
    {
        if(LoadCatalogFile(p, g_catalog))
        {
            Log("catalog loaded (%zu entries) from %s", g_catalog.size(), Narrow(p).c_str());
            return;
        }
    }
    /* Built-in fallback if no file found. */
    const struct
    {
        const wchar_t* exe;
        Vendor v;
        Helper h;
    } kFallback[] = {
        {L"amoeba.exe", Vendor::Ambx, Helper::Com},
        {L"ambx_defender.exe", Vendor::Ambx, Helper::Com},
        {L"ambx defender.exe", Vendor::Ambx, Helper::Com},
        {L"illuminate.exe", Vendor::Ambx, Helper::Com}, /* winmm.dll serves it in-process */
        {L"wmplayer.exe", Vendor::Ambx, Helper::SoftMeter},
        {L"testtool.exe", Vendor::Ambx, Helper::None},
        {L"obduction-win64-shipping.exe", Vendor::Chroma, Helper::None},
        {L"cat_quest_ii.exe", Vendor::Chroma, Helper::None},
        {L"dubwars.exe", Vendor::Chroma, Helper::None},
    };
    for(const auto& f : kFallback)
        g_catalog.push_back({f.exe, f.v, f.h});
    Log("catalog fallback (%zu entries)", g_catalog.size());
}

bool ProcessRunning(const wchar_t* exe_lower)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(snap == INVALID_HANDLE_VALUE)
        return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if(Process32FirstW(snap, &pe))
    {
        do
        {
            if(ToLower(pe.szExeFile) == exe_lower)
            {
                found = true;
                break;
            }
        } while(Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

bool SoftRunning()
{
    return ProcessRunning(L"ambx_soft_capture.exe");
}

void KillSoft()
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(snap == INVALID_HANDLE_VALUE)
        return;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if(Process32FirstW(snap, &pe))
    {
        do
        {
            if(ToLower(pe.szExeFile) == L"ambx_soft_capture.exe")
            {
                HANDLE proc = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                if(proc)
                {
                    TerminateProcess(proc, 0);
                    CloseHandle(proc);
                    Log("killed ambx_soft_capture pid=%lu", pe.th32ProcessID);
                }
            }
        } while(Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

void SpawnSoft(const char* args)
{
    const std::wstring exe = SoftCapturePath();
    if(exe.empty() || GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        Log("soft missing: %s", Narrow(exe).c_str());
        return;
    }
    char path_a[MAX_PATH]{};
    WideCharToMultiByte(CP_ACP, 0, exe.c_str(), -1, path_a, MAX_PATH, nullptr, nullptr);
    std::string cmd = "\"";
    cmd += path_a;
    cmd += "\" ";
    cmd += args;
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<char> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back('\0');
    if(CreateProcessA(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                      nullptr, &si, &pi))
    {
        Log("spawned soft: %s", args);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    else
    {
        Log("spawn soft failed err=%lu", GetLastError());
    }
}

/** First catalog match among running processes (file order = priority). */
bool PickSession(ActiveSession& out)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(snap == INVALID_HANDLE_VALUE)
        return false;

    std::vector<std::wstring> running;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if(Process32FirstW(snap, &pe))
    {
        do
        {
            running.push_back(ToLower(pe.szExeFile));
        } while(Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    for(const CatalogEntry& e : g_catalog)
    {
        for(const std::wstring& r : running)
        {
            if(r == e.exe_lower)
            {
                out.exe_lower = e.exe_lower;
                out.vendor = e.vendor;
                out.helper = e.helper;
                return true;
            }
        }
    }
    return false;
}

void TearDownHelpers(const char* reason)
{
    if(SoftRunning())
        KillSoft();
    g_soft_args.clear();
    const std::string src = Narrow(g_active.exe_lower);
    const char* ended = src.empty() ? "session_watch" : src.c_str();
    if(GwSdk::EndSession(ended))
        Log("EndSession ok (%s) reason=%s", ended, reason);
    else
        Log("EndSession failed (%s) reason=%s", ended, reason);
}

void ApplySession(const ActiveSession& want)
{
    const bool same = (g_active.vendor == want.vendor && g_active.exe_lower == want.exe_lower &&
                       g_active.helper == want.helper);

    if(g_active.vendor != Vendor::None && g_active.vendor != want.vendor)
    {
        Log("vendor switch %s -> %s", VendorName(g_active.vendor), VendorName(want.vendor));
        TearDownHelpers("vendor_switch");
        Sleep(200);
    }

    /* Only amBX uses the soft plane; every other vendor must never share it. */
    if(want.vendor != Vendor::Ambx)
    {
        if(SoftRunning())
            KillSoft();
        g_soft_args.clear();
    }
    else if(want.vendor == Vendor::Ambx)
    {
        const char* args = SoftArgsFor(want.helper);
        if(args)
        {
            if(g_soft_args != args || !SoftRunning())
            {
                if(SoftRunning())
                    KillSoft();
                Sleep(200);
                SpawnSoft(args);
                g_soft_args = args;
            }
        }
        else if(SoftRunning())
        {
            KillSoft();
            g_soft_args.clear();
        }
    }

    if(!same)
    {
        Log("session start exe=%s vendor=%s", Narrow(want.exe_lower).c_str(), VendorName(want.vendor));
    }
    g_active = want;
}

void ClearSession(const char* reason)
{
    if(g_active.vendor == Vendor::None)
    {
        if(SoftRunning())
            KillSoft();
        return;
    }
    Log("session end exe=%s vendor=%s reason=%s", Narrow(g_active.exe_lower).c_str(),
        VendorName(g_active.vendor), reason);
    TearDownHelpers(reason);
    g_active = ActiveSession{};
}

void OpenLog()
{
    wchar_t temp[MAX_PATH]{};
    if(GetTempPathW(MAX_PATH, temp) == 0)
        return;
    const std::wstring path = std::wstring(temp) + L"openrgb_gw_session_watch.log";
    g_log = _wfopen(path.c_str(), L"a");
    if(g_log)
        Log("=== gw_session_watch start ===");
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    OpenLog();
    LoadCatalog();

    /* Prefer our session watch over the legacy amBX-only watcher. */
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(snap != INVALID_HANDLE_VALUE)
    {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        const DWORD self = GetCurrentProcessId();
        if(Process32FirstW(snap, &pe))
        {
            do
            {
                if(pe.th32ProcessID == self)
                    continue;
                const std::wstring name = ToLower(pe.szExeFile);
                if(name == L"ambx_bridge_watch.exe" || name == L"gw_session_watch.exe")
                {
                    HANDLE proc = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                    if(proc)
                    {
                        TerminateProcess(proc, 0);
                        CloseHandle(proc);
                        Log("stopped leftover watcher pid=%lu (%s)", pe.th32ProcessID, Narrow(name).c_str());
                    }
                }
            } while(Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }

    for(;;)
    {
        ActiveSession want;
        if(PickSession(want))
            ApplySession(want);
        else
            ClearSession("idle");
        Sleep(500);
    }
    return 0;
}
