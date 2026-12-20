// SPDX-License-Identifier: GPL-2.0-or-later
// Software-plane capture: mean-color a window (amOEBA / Illuminate-style) or
// the desktop primary monitor into the amBX 9×3 GW01 cube.
//
//   ambx_soft_capture.exe [--title SUBSTR] [--pid N] [--fps N] [--seconds S] [--desktop]
//
// amOEBA does not call CamBXCOM; stock Philips lights it via Illuminate /
// Gaming FXGen mean-color. This tool replaces that hop without Philips USB.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>

#include "../../common/gw_capture_log.h"
#include "../../common/gw_sdk_client.h"
#include "../../common/gw_udp_emit.h"
#include "../cube/ambx_cube.h"
#include "../cube/ambx_mean.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#pragma comment(lib, "ole32.lib")

namespace
{

struct Target
{
    HWND hwnd = nullptr;
    DWORD pid = 0;
    std::wstring title;
};

std::wstring NarrowToWide(const char* s)
{
    if(!s || !s[0])
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if(n <= 0)
        return {};
    std::wstring out((std::size_t)n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), n);
    return out;
}

bool TitleContains(HWND hwnd, const std::wstring& needle)
{
    if(needle.empty())
        return true;
    wchar_t buf[512]{};
    GetWindowTextW(hwnd, buf, 512);
    std::wstring t(buf);
    for(auto& c : t)
        c = (wchar_t)towlower(c);
    std::wstring n = needle;
    for(auto& c : n)
        c = (wchar_t)towlower(c);
    return t.find(n) != std::wstring::npos;
}

struct EnumCtx
{
    DWORD pid = 0;
    std::wstring title;
    Target best{};
};

BOOL CALLBACK EnumProc(HWND hwnd, LPARAM lp)
{
    auto* ctx = (EnumCtx*)lp;
    if(!IsWindowVisible(hwnd))
        return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if(ctx->pid && pid != ctx->pid)
        return TRUE;
    if(!TitleContains(hwnd, ctx->title))
        return TRUE;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if(w < 32 || h < 32)
        return TRUE;
    /* Prefer the largest matching visible client area. */
    RECT bestRc{};
    GetClientRect(ctx->best.hwnd ? ctx->best.hwnd : hwnd, &bestRc);
    const int bestArea = ctx->best.hwnd ? (bestRc.right - bestRc.left) * (bestRc.bottom - bestRc.top) : 0;
    if(w * h >= bestArea)
    {
        wchar_t buf[512]{};
        GetWindowTextW(hwnd, buf, 512);
        ctx->best.hwnd = hwnd;
        ctx->best.pid = pid;
        ctx->best.title = buf;
    }
    return TRUE;
}

Target FindTarget(DWORD pid, const std::wstring& title)
{
    EnumCtx ctx;
    ctx.pid = pid;
    ctx.title = title;
    EnumWindows(EnumProc, (LPARAM)&ctx);
    return ctx.best;
}

std::wstring ToLowerCopy(std::wstring s)
{
    for(auto& c : s)
        c = (wchar_t)towlower(c);
    return s;
}

/** Resolve first PID whose exe basename matches (case-insensitive), e.g. amoeba.exe. */
DWORD FindPidByExe(const std::wstring& exe_name)
{
    if(exe_name.empty())
        return 0;
    const std::wstring want = ToLowerCopy(exe_name);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if(snap == INVALID_HANDLE_VALUE)
        return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD found = 0;
    if(Process32FirstW(snap, &pe))
    {
        do
        {
            if(ToLowerCopy(pe.szExeFile) == want)
            {
                found = pe.th32ProcessID;
                break;
            }
        } while(Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

bool SampleWindowMeanGrid(HWND hwnd, bool desktop, std::uint32_t* grid27)
{
    return AmbxMean::SampleToGrid(hwnd, desktop, grid27);
}

bool SampleAudioMeterGrid(std::uint32_t* grid27)
{
    std::memset(grid27, 0, sizeof(std::uint32_t) * (std::size_t)AmbxCube::kGridCells);
    IMMDeviceEnumerator* enumer = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator),
                                  nullptr,
                                  CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator),
                                  (void**)&enumer);
    if(FAILED(hr) || !enumer)
        return false;
    IMMDevice* dev = nullptr;
    hr = enumer->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
    enumer->Release();
    if(FAILED(hr) || !dev)
        return false;
    IAudioMeterInformation* meter = nullptr;
    hr = dev->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, (void**)&meter);
    dev->Release();
    if(FAILED(hr) || !meter)
        return false;
    float peak = 0.f;
    hr = meter->GetPeakValue(&peak);
    meter->Release();
    if(FAILED(hr))
        return false;
    peak = AmbxCube::Clamp01(peak);
    /* Map level to a cool→hot wash on center column, all heights (Audio FXGen stand-in). */
    const float r = peak;
    const float g = peak * 0.35f;
    const float b = AmbxCube::Clamp01(1.f - peak) * 0.85f + peak * 0.15f;
    const std::uint32_t c = AmbxCube::ToColorRef(r, g, b);
    for(int layer = 0; layer < AmbxCube::kHeightLayers; ++layer)
    {
        for(int row = 0; row < AmbxCube::kCompassRows; ++row)
        {
            const int cell = layer * (AmbxCube::kCompassRows * AmbxCube::kCompassCols) + row * AmbxCube::kCompassCols
                             + 1; /* center column N/C/S */
            grid27[cell] = c;
            if(peak > 0.55f)
            {
                grid27[cell - 1] = AmbxCube::ToColorRef(r * 0.5f, g * 0.5f, b * 0.5f);
                grid27[cell + 1] = AmbxCube::ToColorRef(r * 0.5f, g * 0.5f, b * 0.5f);
            }
        }
    }
    return true; /* emit even when silent so --meter sessions always produce grids */
}

void PrintUsage()
{
    std::fprintf(stderr,
                 "usage: ambx_soft_capture [options]\n"
                 "  --title SUBSTR   window title match (default: amoeba; empty with --exe)\n"
                 "  --exe NAME       match process basename (e.g. amoeba.exe) → largest window\n"
                 "  --pid N          restrict to process id\n"
                 "  --fps N          capture rate (default 20)\n"
                 "  --seconds S      stop after S seconds (default: until window gone)\n"
                 "  --desktop        grab virtual screen (Illuminate-style)\n"
                 "  --meter          render-endpoint peak meter (Audio FXGen / WMP stand-in)\n"
                 "Streams 9x3 grids to GW01 source=amBX.\n");
}

} // namespace

int main(int argc, char** argv)
{
    std::wstring title = L"amoeba";
    std::wstring exe_name;
    bool title_set = false;
    DWORD pid = 0;
    double fps = 20.0;
    double seconds = 0.0; /* 0 = until target gone / Ctrl+C */
    bool desktop = false;
    bool meter = false;

    for(int i = 1; i < argc; ++i)
    {
        const char* a = argv[i];
        if(std::strcmp(a, "--title") == 0 && i + 1 < argc)
        {
            title = NarrowToWide(argv[++i]);
            title_set = true;
        }
        else if(std::strcmp(a, "--exe") == 0 && i + 1 < argc)
            exe_name = NarrowToWide(argv[++i]);
        else if(std::strcmp(a, "--pid") == 0 && i + 1 < argc)
            pid = (DWORD)std::strtoul(argv[++i], nullptr, 10);
        else if(std::strcmp(a, "--fps") == 0 && i + 1 < argc)
            fps = std::atof(argv[++i]);
        else if(std::strcmp(a, "--seconds") == 0 && i + 1 < argc)
            seconds = std::atof(argv[++i]);
        else if(std::strcmp(a, "--desktop") == 0)
            desktop = true;
        else if(std::strcmp(a, "--meter") == 0)
            meter = true;
        else if(std::strcmp(a, "--help") == 0 || std::strcmp(a, "-h") == 0)
        {
            PrintUsage();
            return 0;
        }
        else
        {
            std::fprintf(stderr, "unknown option %s\n", a);
            PrintUsage();
            return 2;
        }
    }
    if(fps <= 0.0)
        fps = 20.0;
    /* Flash projector titles often omit "amoeba" — prefer process match. */
    if(!exe_name.empty() && !title_set)
        title.clear();

    if(meter)
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    GwCapture::BeginSession();
    GwCapture::LogApi("ambx_soft",
                      meter ? "audio meter" : (desktop ? "desktop mean-color" : "window mean-color"));

    const auto t0 = std::chrono::steady_clock::now();
    const int sleep_ms = (int)std::lround(1000.0 / fps);
    std::uint32_t grid[AmbxCube::kGridCells];
    int frames = 0;

    for(;;)
    {
        if(seconds > 0.0)
        {
            const double elapsed =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if(elapsed >= seconds)
                break;
        }

        bool ok = false;
        if(meter)
        {
            ok = SampleAudioMeterGrid(grid);
        }
        else
        {
            Target t{};
            if(!desktop)
            {
                DWORD use_pid = pid;
                if(use_pid == 0 && !exe_name.empty())
                    use_pid = FindPidByExe(exe_name);
                t = FindTarget(use_pid, title);
                /* Legacy watcher still passes --title amoeba; Flash windows often
                   omit that string — fall back to amoeba.exe's largest window. */
                if(!t.hwnd && use_pid == 0 && exe_name.empty() &&
                   (title.empty() || ToLowerCopy(title) == L"amoeba"))
                {
                    const DWORD exe_pid = FindPidByExe(L"amoeba.exe");
                    if(exe_pid)
                        t = FindTarget(exe_pid, std::wstring());
                }
                if(!t.hwnd)
                {
                    if(frames == 0)
                        std::fprintf(stderr,
                                     "waiting for exe~='%ls' title~='%ls' pid=%lu\n",
                                     exe_name.c_str(),
                                     title.c_str(),
                                     (unsigned long)use_pid);
                    else
                        break;
                    Sleep(500);
                    continue;
                }
                if(frames == 0)
                {
                    char detail[256];
                    std::snprintf(detail,
                                  sizeof(detail),
                                  "hwnd=%p pid=%lu",
                                  (void*)t.hwnd,
                                  (unsigned long)t.pid);
                    GwCapture::LogApi("ambx_soft.target", detail);
                    std::wprintf(L"capturing hwnd=%p pid=%lu title='%s'\n",
                                 (void*)t.hwnd,
                                 (unsigned long)t.pid,
                                 t.title.c_str());
                }
            }
            ok = SampleWindowMeanGrid(desktop ? nullptr : t.hwnd, desktop, grid);
        }

        if(ok)
        {
            AmbxCube::EmitGrid(grid);
            ++frames;
        }
        Sleep(sleep_ms > 1 ? sleep_ms : 1);
    }

    char summary[64];
    std::snprintf(summary, sizeof(summary), "frames=%d", frames);
    GwCapture::LogApi("ambx_soft.done", summary);
    GwUdp::ClearDevices();
    GwSdk::EndSession("ambx_soft");
    GwCapture::EndSession();
    if(meter)
        CoUninitialize();
    std::printf("done frames=%d\n", frames);
    return frames > 0 ? 0 : 3;
}
