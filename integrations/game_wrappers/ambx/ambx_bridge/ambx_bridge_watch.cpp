// SPDX-License-Identifier: GPL-2.0-or-later
// Autostart helper: when amOEBA / Illuminate / WMP-like titles appear, spawn
// ambx_soft_capture so the software plane reaches GW01 without babysitting.
//
// Rules are priority-ordered. Soft is restarted when a higher-priority target
// appears (e.g. amOEBA must beat a leftover desktop grab).

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{

struct WatchRule
{
    const wchar_t* process;
    const char* soft_args;
};

/* Soft planes (OpenRGB-only, no Philips). WMP prefers amBXEngineWMP script hook
   when installed; --meter is the no-Philips interim for wmplayer / Audio FXGen. */
const WatchRule kRules[] = {
    {L"illuminate.exe", "--desktop --fps 12"},
    /* OneShot demos use real CHAPTER1.AMBX via ambx_com XOR decode — not soft. */
    {L"wmplayer.exe", "--meter --fps 20"}, /* soft interim; prefer WMP hook when installed */
};

std::wstring SoftCapturePath()
{
    wchar_t local[MAX_PATH]{};
    if(GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0)
        return {};
    return std::wstring(local) + L"\\OpenRGB\\ambx\\ambx_soft_capture.exe";
}

std::wstring ToLower(std::wstring s)
{
    for(auto& c : s)
        c = (wchar_t)towlower(c);
    return s;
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
        return;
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
    if(CreateProcessA(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

const WatchRule* PickRule()
{
    for(const WatchRule& r : kRules)
    {
        if(ProcessRunning(r.process))
            return &r;
    }
    return nullptr;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    std::string active_args;
    for(;;)
    {
        /* Zinc amOEBA/Defender: do NOT patch %TEMP%\*fspext.dll — stock extract
         * + beside-exe Philips amBXLink; OpenRGB capture is CamBXCOM in-proc hooks. */
        const WatchRule* want = PickRule();
        const bool soft_up = ProcessRunning(L"ambx_soft_capture.exe");
        if(!want)
        {
            if(soft_up)
                KillSoft();
            active_args.clear();
        }
        else if(active_args != want->soft_args || !soft_up)
        {
            if(soft_up)
                KillSoft();
            Sleep(200);
            SpawnSoft(want->soft_args);
            active_args = want->soft_args;
        }
        Sleep(500);
    }
    return 0;
}
