// SPDX-License-Identifier: GPL-2.0-or-later
/* A tiny Direct3D 11 "game" for running the built winmm.dll for real (32 or 64-bit).
 * Put winmm.dll beside it. It checks that sound calls still reach Windows with their
 * arguments intact, then draws blue sky over brown ground for 13 s (the light comes on
 * after 10) and pulses a controller it looks up by number. The proof is in the log of a dev copy (build_shims.ps1 -Dev),
 * %TEMP%\openrgb_gw_capture_<exe>_<pid>.log. */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <d3d11_1.h>

#include <cstdio>
#include <cstring>

int main()
{
    int bad = 0;
    const auto check = [&bad](const char* what, bool ok) {
        bad += !ok;
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        std::fflush(stdout);
    };
    char from[MAX_PATH]{}, self[MAX_PATH]{};
    GetModuleFileNameA(GetModuleHandleA("winmm.dll"), from, MAX_PATH);
    GetModuleFileNameA(nullptr, self, MAX_PATH);
    check("our winmm.dll is the one loaded", _strnicmp(from, self, std::strrchr(self, '\\') - self) == 0);

    /* The first call of each goes through the look-up, the second straight on. */
    for(int i = 0; i < 2; ++i)
    {
        const DWORD a = timeGetTime();
        Sleep(20);
        const DWORD b = timeGetTime();
        check("timeGetTime", b - a >= 10 && b - a < 2000);
        WAVEFORMATEX f{WAVE_FORMAT_PCM, 2, 44100, 176400, 4, 16, 0};
        /* six arguments, two of them on the stack: an invalid format must be told apart */
        const MMRESULT good = waveOutOpen(nullptr, WAVE_MAPPER, &f, 0, 0, WAVE_FORMAT_QUERY);
        f.nChannels = 0;
        const MMRESULT wrong = waveOutOpen(nullptr, WAVE_MAPPER, &f, 0, 0, WAVE_FORMAT_QUERY);
        check("waveOutOpen (6 arguments)", good != wrong && (good == MMSYSERR_NOERROR || good == MMSYSERR_BADDEVICEID));
        char err[MAXERRORLENGTH]{};
        check("waveOutGetErrorTextA", waveOutGetErrorTextA(MMSYSERR_NOMEM, err, sizeof(err)) == 0 && err[0]);
        TIMECAPS caps{};
        check("timeGetDevCaps", timeGetDevCaps(&caps, sizeof(caps)) == 0 && caps.wPeriodMin >= 1);
    }

    HWND w = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, "STATIC", "shim test", WS_POPUP, 0, 0, 320, 180, nullptr, nullptr, nullptr, nullptr);
    ShowWindow(w, SW_SHOWNOACTIVATE);
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 320, sd.BufferDesc.Height = 180;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = w;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain* sc = nullptr;
    if(FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, nullptr, &ctx)))
    {
        std::puts("no Direct3D 11 here");
        return 2;
    }
    ID3D11Texture2D* back = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11DeviceContext1* ctx1 = nullptr;
    sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back);
    dev->CreateRenderTargetView(back, nullptr, &rtv);
    ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&ctx1);

    HMODULE xi = LoadLibraryA("xinput1_4.dll");
    struct Motors { WORD left, right; };
    using Fn = DWORD(WINAPI*)(DWORD, Motors*);
    const Fn set_state = xi ? (Fn)GetProcAddress(xi, (LPCSTR)3) : nullptr;
    check("XInputSetState found by number", set_state != nullptr);

    const float sky[4] = {0.05f, 0.15f, 0.40f, 1}, ground[4] = {0.30f, 0.15f, 0.02f, 1};
    const D3D11_RECT low{0, 90, 320, 180};
    const ULONGLONG t0 = GetTickCount64();
    bool on = false;
    for(;;)
    {
        const ULONGLONG t = GetTickCount64() - t0;
        if(t > 13000)
            break;
        ctx->ClearRenderTargetView(rtv, sky);
        if(ctx1)
            ctx1->ClearView(rtv, ground, &low, 1);
        const bool want = t > 11000 && t < 12000;
        if(set_state && want != on)
        {
            Motors m{(WORD)(want ? 40000 : 0), (WORD)(want ? 20000 : 0)};
            set_state(3, &m);
            on = want;
        }
        sc->Present(1, 0);
        MSG msg;
        while(PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
    }
    std::printf("fails %d\n", bad);
    return bad;
}
