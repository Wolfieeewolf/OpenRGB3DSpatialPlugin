// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Game-frame base light for the winmm amBX shim (our own take on the idea behind
 * Philips' Gaming FXGen).
 *
 * The game's own drawing is read inside the game process, at the moment it
 * presents a frame, so the light follows the game only: never the desktop, never
 * a window on top, and nothing when the game is minimised (the light fades out).
 *
 *   Direct3D 8 / 9 (also DXVK's d3d9) : device / swap-chain Present
 *   DXGI 1.x with Direct3D 10 / 11 (also DXVK's d3d11) : swap-chain Present / Present1
 *   OpenGL : wglSwapBuffers / wglSwapLayerBuffers / gdi32 SwapBuffers
 *
 * Hooks go in through the import tables the winmm proxy already patches
 * (ambx_proxy.cpp), plus GetProcAddress for engines that look the API up at run
 * time. From the creation calls the object's own v-table slots are patched.
 *
 * Each read is a small, throttled GPU copy (a few frames late, never a stall on
 * the frame being drawn), averaged into the 9 compass spots on three heights (sky up
 * high, ground down low, see ambx_framezones.h) and sent as the layer under the
 * game's own amBX lights: any cell the game lights wins. It runs for games that look
 * for Philips' FXGen (made to have this light under their own) and for games with no
 * amBX at all; games with their own lighting are followed exactly.
 * OPENRGB_AMBX_FXGEN=1 forces it on, =0 turns all of it off (dev copies only).
 *
 * Native Vulkan and Direct3D 12 are not read (no amBX game uses them).
 */
#include <windows.h>
#include <d3d9.h>
#include <d3d10_1.h>
#include <d3d11.h>
#include <dxgi1_2.h>

#include "../../common/gw_capture_log.h"
#include "../../common/gw_udp_emit.h"
#include "../cube/ambx_cube.h"
#include "ambx_framezones.h"
#include "ambx_gamehooks.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace AmbxCube
{
extern void (*g_grid_under)(std::uint32_t* grid27, const AmbxPlayer::Frame& frame);
}

namespace AmbxFrameHook
{
namespace
{
HMODULE g_self = nullptr;
bool g_enabled = false; /* hooks installed (OPENRGB_AMBX_FXGEN not 0) */
/* Frames read and the base light sent. On when the game asks for Philips'
 * FXGen (it was made to have that light under its own), is an FXGen-only
 * title, OPENRGB_AMBX_FXGEN=1, or has drawn for kAutoOnMs without opening
 * amBX (a game with no amBX of its own). A game with its own lighting is
 * followed exactly, dark cells included. */
std::atomic<bool> g_active{false};
std::atomic<bool> g_auto_on{false};     /* on only because no amBX was opened */
std::atomic<bool> g_ambx_opened{false}; /* the game opened amBX */
std::atomic<ULONGLONG> g_first_present{0};
constexpr ULONGLONG kAutoOnMs = 10000;

void Activate([[maybe_unused]] const char* why)
{
    if(g_active.exchange(true))
        return;
    GW_LOG("fxgen.on", "game-frame base light on (%s)", why);
}

/* Called at each frame the game shows: the base light is wanted now? */
bool Live()
{
    if(g_active.load(std::memory_order_relaxed))
        return true;
    if(g_ambx_opened.load(std::memory_order_relaxed))
        return false;
    const ULONGLONG now = GetTickCount64();
    ULONGLONG first = g_first_present.load(std::memory_order_relaxed);
    if(!first)
    {
        g_first_present.compare_exchange_strong(first, now);
        return false;
    }
    if(now - first < kAutoOnMs)
        return false;
    g_auto_on = true;
    GW_CAPTURE(BeginSession());
    Activate("game showed frames for 10 s without opening amBX");
    return true;
}

/* ============================================================ small image */

constexpr int kSmallW = 32;
constexpr int kSmallH = 18;

struct Small
{
    int w = 0;
    int h = 0;
    float rgb[kSmallW * kSmallH * 3]{};
    void Set(int x, int y, float r, float g, float b)
    {
        float* p = &rgb[(y * w + x) * 3];
        p[0] = r;
        p[1] = g;
        p[2] = b;
    }
};

/* ================================================================ base out */

SRWLOCK g_lock = SRWLOCK_INIT;
constexpr int kZones = AmbxFrameZones::kZones;
float g_target[kZones][3]{};
DWORD g_target_at = 0;     /* GetTickCount of the last frame read */
std::uint32_t g_base[27]{}; /* last smoothed grid, ColorRef */
std::atomic<DWORD> g_player_at{0};
std::atomic<bool> g_thread_started{false};
std::atomic<bool> g_logged_first{false};

void Submit(const Small& s)
{
    if(s.w <= 0 || s.h <= 0)
        return;
    float out[kZones][3];
    AmbxFrameZones::Average(s.rgb, s.w, s.h, out);
    float sum = 0.f;
    for(int i = 0; i < s.w * s.h * 3; ++i)
        sum += s.rgb[i];
    AmbxGameHooks::Picture(sum / (float)(s.w * s.h * 3));
    AcquireSRWLockExclusive(&g_lock);
    std::memcpy(g_target, out, sizeof(out));
    g_target_at = GetTickCount();
    ReleaseSRWLockExclusive(&g_lock);
}

/* Player frames arrive here (ambx_cube.cpp EmitPlayerFrame): cells the game
 * does not light take the base colour. */
void GridUnder(std::uint32_t* grid27, const AmbxPlayer::Frame& frame)
{
    g_player_at = GetTickCount();
    if(!g_active.load(std::memory_order_relaxed))
        return;
    std::uint32_t base[27];
    AcquireSRWLockShared(&g_lock);
    std::memcpy(base, g_base, sizeof(base));
    ReleaseSRWLockShared(&g_lock);
    for(int i = 0; i < 27; ++i)
        if(!frame.light_set[i] || grid27[i] == 0)
            grid27[i] = base[i];
}

DWORD WINAPI BaseThread(void*)
{
    float cur[kZones][3]{};
    bool sent_lit = false, sent_fx = false;
    DWORD last = GetTickCount();
    for(;;)
    {
        Sleep(33);
        const DWORD now = GetTickCount();
        const float dt = (float)(now - last) / 1000.f;
        last = now;
        float target[kZones][3];
        AcquireSRWLockShared(&g_lock);
        std::memcpy(target, g_target, sizeof(target));
        const DWORD at = g_target_at;
        ReleaseSRWLockShared(&g_lock);
        /* No frames for a second (minimised, loading, paused render): fade out. */
        const bool stale = now - at > 1000;
        const float tau = stale ? 0.5f : 0.12f;
        const float k = 1.f - std::exp(-dt / tau);
        std::uint32_t grid[27];
        bool lit = false;
        for(int c = 0; c < kZones; ++c)
        {
            for(int ch = 0; ch < 3; ++ch)
            {
                const float t = stale ? 0.f : target[c][ch];
                cur[c][ch] += (t - cur[c][ch]) * k;
                if(cur[c][ch] < 0.004f && t == 0.f)
                    cur[c][ch] = 0.f;
            }
            const std::uint32_t cref = AmbxCube::ToColorRef(cur[c][0], cur[c][1], cur[c][2]);
            lit = lit || cref != 0;
            grid[c] = cref;
        }
        AcquireSRWLockExclusive(&g_lock);
        std::memcpy(g_base, grid, sizeof(grid));
        ReleaseSRWLockExclusive(&g_lock);
        /* Event effects from the per-game hooks (fan, rumble, light accents). */
        float fan[9]{}, rumble[9]{}, speed[9]{};
        std::uint8_t wave[9]{};
        const bool fx = AmbxGameHooks::Mix(now, grid, fan, rumble, speed, wave);
        /* While the game's own amBX output runs it carries the base (GridUnder);
         * otherwise send it here, plus one dark grid / quiet aux once done. */
        if(g_active.load() && now - g_player_at.load() > 150 && (lit || sent_lit || fx || sent_fx))
        {
            if(fx || sent_fx)
            {
#ifdef GW_DEV_LOG
                static DWORD s_aux_log = 0;
                if(now - s_aux_log >= 250 || !fx)
                {
                    s_aux_log = now;
                    float fmax = 0.f, rleft = 0.f, rright = 0.f; /* the middle counts for both */
                    for(int c = 0; c < 9; ++c)
                    {
                        fmax = fan[c] > fmax ? fan[c] : fmax;
                        rleft = c % 3 != 2 && rumble[c] > rleft ? rumble[c] : rleft;
                        rright = c % 3 != 0 && rumble[c] > rright ? rumble[c] : rright;
                    }
                    GW_LOG_ALWAYS("fx.aux", "fan %.2f rumble %.2f left %.2f right %.2f", fmax,
                                  rleft > rright ? rleft : rright, rleft, rright);
                }
#endif
                AmbxCube::EmitGrid(grid, false);
                GwUdp::EmitAmbxAux(fan, rumble, speed, nullptr, wave); /* flushes grid + aux */
            }
            else
                AmbxCube::EmitGrid(grid, true);
            sent_lit = lit;
            sent_fx = fx;
        }
    }
}

void StartBase([[maybe_unused]] const char* api)
{
#ifdef GW_DEV_LOG
    if(!g_logged_first.exchange(true))
    {
        GW_LOG("fxgen.frame", "first game frame read (%s)", api);
    }
#endif
    if(g_thread_started.exchange(true))
        return;
    if(HANDLE h = CreateThread(nullptr, 0, &BaseThread, nullptr, 0, nullptr))
        CloseHandle(h);
}

#ifdef GW_DEV_LOG
void LogOnce(std::atomic<bool>& flag, const char* what)
{
    if(!flag.exchange(true))
        GW_CAPTURE(LogApi("fxgen.hook", what));
}
#else
#define LogOnce(...) ((void)0)
#endif

/* ========================================================== v-table slots */

struct VSlot
{
    void** vtbl;
    int slot;
    void* orig;
};
constexpr int kMaxSlots = 96;
VSlot g_slots[kMaxSlots];
std::atomic<int> g_nslots{0};
SRWLOCK g_slot_lock = SRWLOCK_INIT;

void* OrigFor(void* obj, int slot)
{
    void** vt = *reinterpret_cast<void***>(obj);
    const int n = g_nslots.load(std::memory_order_acquire);
    for(int i = 0; i < n; ++i)
        if(g_slots[i].vtbl == vt && g_slots[i].slot == slot)
            return g_slots[i].orig;
    return nullptr;
}

void PatchSlot(void* obj, int slot, void* hook)
{
    if(!obj)
        return;
    void** vt = *reinterpret_cast<void***>(obj);
    AcquireSRWLockExclusive(&g_slot_lock);
    const int n = g_nslots.load(std::memory_order_relaxed);
    bool known = false;
    for(int i = 0; i < n && !known; ++i)
        known = g_slots[i].vtbl == vt && g_slots[i].slot == slot;
    if(!known && n < kMaxSlots && vt[slot] != hook)
    {
        DWORD old = 0;
        if(VirtualProtect(&vt[slot], sizeof(void*), PAGE_EXECUTE_READWRITE, &old))
        {
            g_slots[n] = {vt, slot, vt[slot]};
            g_nslots.store(n + 1, std::memory_order_release);
            vt[slot] = hook;
            VirtualProtect(&vt[slot], sizeof(void*), old, &old);
            FlushInstructionCache(GetCurrentProcess(), &vt[slot], sizeof(void*));
        }
    }
    ReleaseSRWLockExclusive(&g_slot_lock);
}

template<class Fn> Fn Orig(void* obj, int slot)
{
    return reinterpret_cast<Fn>(OrigFor(obj, slot));
}

/* One read per this many ms per API (the light smooths over 120 ms anyway). */
bool Due(DWORD& last, DWORD every)
{
    const DWORD now = GetTickCount();
    if(now - last < every)
        return false;
    last = now;
    return true;
}

/* Set while this thread runs our own Direct3D work under a state lock: freeing
 * or making a surface calls the device's Release / AddRef through its v-table
 * (our Release hook), which must then pass straight through, never wait on
 * the lock this thread holds. */
thread_local int t_own = 0;
struct Own
{
    Own() { ++t_own; }
    ~Own() { --t_own; }
};

thread_local int t_depth = 0; /* a Present that calls another Present */
struct Depth
{
    bool outer;
    Depth() : outer(t_depth++ == 0) {}
    ~Depth() { --t_depth; }
};

/* ================================================================= pixels */

float U8(std::uint32_t v)
{
    return (float)v / 255.f;
}

float Half(std::uint16_t h)
{
    const std::uint32_t e = (h >> 10) & 0x1f, m = h & 0x3ff;
    float v;
    if(e == 0)
        v = std::ldexp((float)m, -24);
    else if(e == 31)
        v = 1.f;
    else
        v = std::ldexp((float)(m | 0x400), (int)e - 25);
    return (h & 0x8000) ? 0.f : v;
}

float LinToSrgb(float v)
{
    if(v <= 0.f)
        return 0.f;
    if(v >= 1.f)
        return 1.f;
    return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f;
}

enum class Px
{
    None,
    BGRX8,  /* D3DFMT_X8R8G8B8 / A8R8G8B8, DXGI B8G8R8A8 / B8G8R8X8 */
    RGBX8,  /* DXGI R8G8B8A8 */
    RGB10A2,
    RGBA16F,
    R5G6B5,
    X1R5G5B5,
    A2R10G10B10, /* D3D9 */
};

void ReadPx(Px f, const std::uint8_t* p, float& r, float& g, float& b)
{
    switch(f)
    {
    case Px::BGRX8:
        b = U8(p[0]), g = U8(p[1]), r = U8(p[2]);
        break;
    case Px::RGBX8:
        r = U8(p[0]), g = U8(p[1]), b = U8(p[2]);
        break;
    case Px::RGB10A2:
    {
        const std::uint32_t v = *reinterpret_cast<const std::uint32_t*>(p);
        r = (v & 1023) / 1023.f, g = ((v >> 10) & 1023) / 1023.f, b = ((v >> 20) & 1023) / 1023.f;
        break;
    }
    case Px::A2R10G10B10:
    {
        const std::uint32_t v = *reinterpret_cast<const std::uint32_t*>(p);
        b = (v & 1023) / 1023.f, g = ((v >> 10) & 1023) / 1023.f, r = ((v >> 20) & 1023) / 1023.f;
        break;
    }
    case Px::RGBA16F:
    {
        const auto* h = reinterpret_cast<const std::uint16_t*>(p);
        r = LinToSrgb(Half(h[0])), g = LinToSrgb(Half(h[1])), b = LinToSrgb(Half(h[2]));
        break;
    }
    case Px::R5G6B5:
    {
        const std::uint16_t v = *reinterpret_cast<const std::uint16_t*>(p);
        r = ((v >> 11) & 31) / 31.f, g = ((v >> 5) & 63) / 63.f, b = (v & 31) / 31.f;
        break;
    }
    case Px::X1R5G5B5:
    {
        const std::uint16_t v = *reinterpret_cast<const std::uint16_t*>(p);
        r = ((v >> 10) & 31) / 31.f, g = ((v >> 5) & 31) / 31.f, b = (v & 31) / 31.f;
        break;
    }
    default:
        r = g = b = 0.f;
    }
}

int PxBytes(Px f)
{
    return (f == Px::R5G6B5 || f == Px::X1R5G5B5) ? 2 : f == Px::RGBA16F ? 8 : 4;
}

/** Box-average a mapped w×h picture down to the small image. `step` > 1 reads a
 *  sparse sample of large pictures (D3D8 full-size copies). */
void Downsample(Px f, const std::uint8_t* bits, int pitch, int w, int h, Small& s)
{
    s.w = w < kSmallW ? w : kSmallW;
    s.h = h < kSmallH ? h : kSmallH;
    const int bpp = PxBytes(f);
    for(int sy = 0; sy < s.h; ++sy)
        for(int sx = 0; sx < s.w; ++sx)
        {
            const int x0 = sx * w / s.w, x1 = (sx + 1) * w / s.w;
            const int y0 = sy * h / s.h, y1 = (sy + 1) * h / s.h;
            const int stepx = (x1 - x0) > 8 ? (x1 - x0) / 8 : 1;
            const int stepy = (y1 - y0) > 8 ? (y1 - y0) / 8 : 1;
            double r = 0, g = 0, b = 0;
            int n = 0;
            for(int y = y0; y < y1; y += stepy)
                for(int x = x0; x < x1; x += stepx)
                {
                    float pr, pg, pb;
                    ReadPx(f, bits + (size_t)y * pitch + (size_t)x * bpp, pr, pg, pb);
                    r += pr, g += pg, b += pb, ++n;
                }
            if(n)
                s.Set(sx, sy, (float)(r / n), (float)(g / n), (float)(b / n));
        }
}

/* ============================================================== Direct3D 9 */

std::atomic<bool> g_log_d9{false}, g_log_d9_fail{false};

struct D9State
{
    IDirect3DDevice9* dev = nullptr; /* key, no reference held */
    IDirect3DSurface9* rt[3]{};
    IDirect3DSurface9* sys[3]{};
    IDirect3DSurface9* resolve = nullptr;
    bool pending[3]{};
    unsigned tick = 0;
    DWORD last = 0;
    bool broken = false;
    bool ever_ok = false;
    int Ours() const
    {
        int n = resolve ? 1 : 0;
        for(int i = 0; i < 3; ++i)
            n += (rt[i] ? 1 : 0) + (sys[i] ? 1 : 0);
        return n;
    }
    void Free()
    {
        for(int i = 0; i < 3; ++i)
        {
            if(rt[i])
                rt[i]->Release();
            if(sys[i])
                sys[i]->Release();
            rt[i] = sys[i] = nullptr;
            pending[i] = false;
        }
        if(resolve)
            resolve->Release();
        resolve = nullptr;
    }
};
D9State g_d9[4];
SRWLOCK g_d9_lock = SRWLOCK_INIT;

D9State* D9Find(IDirect3DDevice9* dev, bool make)
{
    for(auto& s : g_d9)
        if(s.dev == dev)
            return &s;
    if(make)
        for(auto& s : g_d9)
            if(!s.dev)
            {
                s = D9State{};
                s.dev = dev;
                return &s;
            }
    return nullptr;
}

constexpr UINT kD9W = 32, kD9H = 18;

void D9Capture(IDirect3DDevice9* dev, IDirect3DSurface9* bb)
{
    if(!Live())
        return;
    Own own;
    AcquireSRWLockExclusive(&g_d9_lock);
    D9State* s = D9Find(dev, true);
    if(!s || s->broken || !Due(s->last, 40))
    {
        ReleaseSRWLockExclusive(&g_d9_lock);
        return;
    }
    const unsigned t = s->tick++;
    const int wr = (int)(t % 3), rd = (int)((t + 1) % 3);
    if(s->pending[rd] && s->sys[rd]
       && SUCCEEDED(dev->GetRenderTargetData(s->rt[rd], s->sys[rd])))
    {
        D3DLOCKED_RECT lr{};
        if(SUCCEEDED(s->sys[rd]->LockRect(&lr, nullptr, D3DLOCK_READONLY)))
        {
            Small sm;
            Downsample(Px::BGRX8, static_cast<const std::uint8_t*>(lr.pBits), lr.Pitch, kD9W, kD9H, sm);
            s->sys[rd]->UnlockRect();
            Submit(sm);
            StartBase("Direct3D 9");
        }
        s->pending[rd] = false;
    }
    if(!s->rt[wr])
        dev->CreateRenderTarget(kD9W, kD9H, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &s->rt[wr], nullptr);
    if(!s->sys[wr])
        dev->CreateOffscreenPlainSurface(kD9W, kD9H, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &s->sys[wr], nullptr);
    bool ok = false;
    if(s->rt[wr] && s->sys[wr])
    {
        ok = SUCCEEDED(dev->StretchRect(bb, nullptr, s->rt[wr], nullptr, D3DTEXF_LINEAR));
        if(!ok)
        {
            /* Multisampled back buffers: resolve at full size first. */
            D3DSURFACE_DESC d{};
            if(SUCCEEDED(bb->GetDesc(&d)) && d.MultiSampleType != D3DMULTISAMPLE_NONE)
            {
                if(!s->resolve)
                    dev->CreateRenderTarget(d.Width, d.Height, d.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &s->resolve,
                                            nullptr);
                ok = s->resolve && SUCCEEDED(dev->StretchRect(bb, nullptr, s->resolve, nullptr, D3DTEXF_NONE))
                     && SUCCEEDED(dev->StretchRect(s->resolve, nullptr, s->rt[wr], nullptr, D3DTEXF_LINEAR));
            }
        }
    }
    s->pending[wr] = ok;
    if(!ok && s->tick > 30 && !s->pending[0] && !s->pending[1] && !s->pending[2])
    {
        /* Never once worked in 30 tries: stop touching this device. */
        if(!s->ever_ok)
        {
            s->broken = true;
            s->Free();
        }
    }
    s->ever_ok = s->ever_ok || ok;
    ReleaseSRWLockExclusive(&g_d9_lock);
    if(!ok && s->broken)
        LogOnce(g_log_d9_fail, "Direct3D 9: back buffer cannot be read on this device");
}

void D9Release(IDirect3DDevice9* dev)
{
    Own own;
    AcquireSRWLockExclusive(&g_d9_lock);
    if(D9State* s = D9Find(dev, false))
        s->Free();
    ReleaseSRWLockExclusive(&g_d9_lock);
}

using FnD9Release = ULONG(STDMETHODCALLTYPE*)(IDirect3DDevice9*);
using FnD9Reset = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using FnD9Present = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using FnD9PresentEx = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, const RECT*, const RECT*, HWND, const RGNDATA*,
                                                  DWORD);
using FnD9ResetEx = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9Ex*, D3DPRESENT_PARAMETERS*, D3DDISPLAYMODEEX*);
using FnD9ScPresent = HRESULT(STDMETHODCALLTYPE*)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND,
                                                  const RGNDATA*, DWORD);

/* Our surfaces each hold a device reference: when only those are left, the game
 * has let go of the device, so free them and let it close. */
ULONG STDMETHODCALLTYPE Hook_D9Release(IDirect3DDevice9* dev)
{
    auto orig = Orig<FnD9Release>(dev, 2);
    if(t_own)
        return orig(dev);
    ULONG r = orig(dev);
    Own own;
    AcquireSRWLockExclusive(&g_d9_lock);
    D9State* s = D9Find(dev, false);
    if(s && s->Ours() > 0 && (int)r == s->Ours())
    {
        s->Free();
        s->dev = nullptr;
        r = 0;
    }
    ReleaseSRWLockExclusive(&g_d9_lock);
    return r;
}

void D9FromDevice(IDirect3DDevice9* dev)
{
    if(!Live())
        return;
    IDirect3DSurface9* bb = nullptr;
    if(SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb)
    {
        D9Capture(dev, bb);
        Own own;
        bb->Release();
    }
}

HRESULT STDMETHODCALLTYPE Hook_D9Present(IDirect3DDevice9* dev, const RECT* a, const RECT* b, HWND w, const RGNDATA* r)
{
    Depth d;
    if(d.outer)
        AmbxGameHooks::OnFrame();
    if(d.outer)
        D9FromDevice(dev);
    return Orig<FnD9Present>(dev, 17)(dev, a, b, w, r);
}

HRESULT STDMETHODCALLTYPE Hook_D9PresentEx(IDirect3DDevice9Ex* dev, const RECT* a, const RECT* b, HWND w,
                                           const RGNDATA* r, DWORD f)
{
    Depth d;
    if(d.outer)
        AmbxGameHooks::OnFrame();
    if(d.outer)
        D9FromDevice(dev);
    return Orig<FnD9PresentEx>(dev, 121)(dev, a, b, w, r, f);
}

HRESULT STDMETHODCALLTYPE Hook_D9ScPresent(IDirect3DSwapChain9* sc, const RECT* a, const RECT* b, HWND w,
                                           const RGNDATA* r, DWORD f)
{
    Depth d;
    if(d.outer)
        AmbxGameHooks::OnFrame();
    if(d.outer && Live())
    {
        Own own;
        IDirect3DDevice9* dev = nullptr;
        IDirect3DSurface9* bb = nullptr;
        if(SUCCEEDED(sc->GetDevice(&dev)) && dev)
        {
            if(SUCCEEDED(sc->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb)
            {
                D9Capture(dev, bb);
                bb->Release();
            }
            dev->Release();
        }
    }
    return Orig<FnD9ScPresent>(sc, 3)(sc, a, b, w, r, f);
}

HRESULT STDMETHODCALLTYPE Hook_D9Reset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp)
{
    D9Release(dev); /* default-pool surfaces must go before a Reset */
    return Orig<FnD9Reset>(dev, 16)(dev, pp);
}

HRESULT STDMETHODCALLTYPE Hook_D9ResetEx(IDirect3DDevice9Ex* dev, D3DPRESENT_PARAMETERS* pp, D3DDISPLAYMODEEX* m)
{
    D9Release(dev);
    return Orig<FnD9ResetEx>(dev, 132)(dev, pp, m);
}

void D9HookDevice(IDirect3DDevice9* dev)
{
    if(!dev)
        return;
    PatchSlot(dev, 2, (void*)&Hook_D9Release);
    PatchSlot(dev, 16, (void*)&Hook_D9Reset);
    PatchSlot(dev, 17, (void*)&Hook_D9Present);
    IDirect3DDevice9Ex* ex = nullptr;
    if(SUCCEEDED(dev->QueryInterface(__uuidof(IDirect3DDevice9Ex), (void**)&ex)) && ex)
    {
        PatchSlot(ex, 121, (void*)&Hook_D9PresentEx);
        PatchSlot(ex, 132, (void*)&Hook_D9ResetEx);
        ex->Release();
    }
    IDirect3DSwapChain9* sc = nullptr;
    if(SUCCEEDED(dev->GetSwapChain(0, &sc)) && sc)
    {
        PatchSlot(sc, 3, (void*)&Hook_D9ScPresent);
        sc->Release();
    }
    LogOnce(g_log_d9, "Direct3D 9 device hooked");
}

using FnD9CreateDevice = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD,
                                                     D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
using FnD9CreateDeviceEx = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9Ex*, UINT, D3DDEVTYPE, HWND, DWORD,
                                                       D3DPRESENT_PARAMETERS*, D3DDISPLAYMODEEX*,
                                                       IDirect3DDevice9Ex**);

HRESULT STDMETHODCALLTYPE Hook_D9CreateDevice(IDirect3D9* d3d, UINT a, D3DDEVTYPE t, HWND w, DWORD f,
                                              D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out)
{
    const HRESULT hr = Orig<FnD9CreateDevice>(d3d, 16)(d3d, a, t, w, f, pp, out);
    if(SUCCEEDED(hr) && out)
        D9HookDevice(*out);
    return hr;
}

HRESULT STDMETHODCALLTYPE Hook_D9CreateDeviceEx(IDirect3D9Ex* d3d, UINT a, D3DDEVTYPE t, HWND w, DWORD f,
                                                D3DPRESENT_PARAMETERS* pp, D3DDISPLAYMODEEX* m,
                                                IDirect3DDevice9Ex** out)
{
    const HRESULT hr = Orig<FnD9CreateDeviceEx>(d3d, 20)(d3d, a, t, w, f, pp, m, out);
    if(SUCCEEDED(hr) && out)
        D9HookDevice(*out);
    return hr;
}

/* ============================================================== Direct3D 8 */
/* No d3d8.h in current SDKs: the few calls needed go through raw slots. */

std::atomic<bool> g_log_d8{false};

using FnD8Release = ULONG(STDMETHODCALLTYPE*)(void*);
using FnD8Reset = HRESULT(STDMETHODCALLTYPE*)(void*, void*);
using FnD8Present = HRESULT(STDMETHODCALLTYPE*)(void*, const RECT*, const RECT*, HWND, const RGNDATA*);
using FnD8GetBackBuffer = HRESULT(STDMETHODCALLTYPE*)(void*, UINT, UINT, void**);
using FnD8CreateImageSurface = HRESULT(STDMETHODCALLTYPE*)(void*, UINT, UINT, UINT, void**);
using FnD8CopyRects = HRESULT(STDMETHODCALLTYPE*)(void*, void*, const RECT*, UINT, void*, const POINT*);
using FnD8GetDesc = HRESULT(STDMETHODCALLTYPE*)(void*, void*);
using FnD8LockRect = HRESULT(STDMETHODCALLTYPE*)(void*, D3DLOCKED_RECT*, const RECT*, DWORD);
using FnD8UnlockRect = HRESULT(STDMETHODCALLTYPE*)(void*);
using FnD8CreateDevice = HRESULT(STDMETHODCALLTYPE*)(void*, UINT, UINT, HWND, DWORD, void*, void**);

struct D8Desc /* D3DSURFACE_DESC, Direct3D 8 layout */
{
    UINT Format, Type;
    DWORD Usage;
    UINT Pool, Size, MultiSampleType, Width, Height;
};

template<class Fn> Fn Slot(void* obj, int i)
{
    return reinterpret_cast<Fn>((*reinterpret_cast<void***>(obj))[i]);
}

struct D8State
{
    void* dev = nullptr;
    void* img = nullptr;
    UINT w = 0, h = 0, fmt = 0;
    DWORD last = 0;
    bool broken = false;
};
D8State g_d8[2];
SRWLOCK g_d8_lock = SRWLOCK_INIT;

D8State* D8Find(void* dev, bool make)
{
    for(auto& s : g_d8)
        if(s.dev == dev)
            return &s;
    if(make)
        for(auto& s : g_d8)
            if(!s.dev)
            {
                s = D8State{};
                s.dev = dev;
                return &s;
            }
    return nullptr;
}

void D8Free(D8State* s)
{
    if(s && s->img)
    {
        Slot<FnD8Release>(s->img, 2)(s->img);
        s->img = nullptr;
    }
}

Px D8Format(UINT f)
{
    switch(f)
    {
    case 21: /* A8R8G8B8 */
    case 22: /* X8R8G8B8 */
        return Px::BGRX8;
    case 23:
        return Px::R5G6B5;
    case 24: /* X1R5G5B5 */
    case 25: /* A1R5G5B5 */
        return Px::X1R5G5B5;
    default:
        return Px::None;
    }
}

/* Direct3D 8 has no StretchRect: copy the whole back buffer to system memory,
 * ten times a second, and sample it sparsely. */
void D8Capture(void* dev)
{
    if(!Live())
        return;
    Own own;
    AcquireSRWLockExclusive(&g_d8_lock);
    D8State* s = D8Find(dev, true);
    if(!s || s->broken || !Due(s->last, 100))
    {
        ReleaseSRWLockExclusive(&g_d8_lock);
        return;
    }
    void* bb = nullptr;
    if(SUCCEEDED(Slot<FnD8GetBackBuffer>(dev, 16)(dev, 0, 0, &bb)) && bb)
    {
        D8Desc d{};
        const bool desc_ok = SUCCEEDED(Slot<FnD8GetDesc>(bb, 8)(bb, &d));
        const Px px = desc_ok ? D8Format(d.Format) : Px::None;
        if(!desc_ok || px == Px::None || d.MultiSampleType != 0)
            s->broken = true;
        else
        {
            if(s->img && (s->w != d.Width || s->h != d.Height || s->fmt != d.Format))
                D8Free(s);
            if(!s->img && SUCCEEDED(Slot<FnD8CreateImageSurface>(dev, 27)(dev, d.Width, d.Height, d.Format, &s->img)))
                s->w = d.Width, s->h = d.Height, s->fmt = d.Format;
            if(s->img && SUCCEEDED(Slot<FnD8CopyRects>(dev, 28)(dev, bb, nullptr, 0, s->img, nullptr)))
            {
                D3DLOCKED_RECT lr{};
                if(SUCCEEDED(Slot<FnD8LockRect>(s->img, 9)(s->img, &lr, nullptr, 0x10 /* READONLY */)))
                {
                    Small sm;
                    Downsample(px, static_cast<const std::uint8_t*>(lr.pBits), lr.Pitch, (int)s->w, (int)s->h, sm);
                    Slot<FnD8UnlockRect>(s->img, 10)(s->img);
                    Submit(sm);
                    StartBase("Direct3D 8");
                }
            }
        }
        Slot<FnD8Release>(bb, 2)(bb);
    }
    if(s->broken)
        D8Free(s);
    ReleaseSRWLockExclusive(&g_d8_lock);
}

ULONG STDMETHODCALLTYPE Hook_D8Release(void* dev)
{
    if(t_own)
        return Orig<FnD8Release>(dev, 2)(dev);
    ULONG r = Orig<FnD8Release>(dev, 2)(dev);
    Own own;
    AcquireSRWLockExclusive(&g_d8_lock);
    D8State* s = D8Find(dev, false);
    if(s && s->img && r == 1)
    {
        D8Free(s);
        s->dev = nullptr;
        r = 0;
    }
    ReleaseSRWLockExclusive(&g_d8_lock);
    return r;
}

HRESULT STDMETHODCALLTYPE Hook_D8Reset(void* dev, void* pp)
{
    {
        Own own;
        AcquireSRWLockExclusive(&g_d8_lock);
        D8Free(D8Find(dev, false));
        ReleaseSRWLockExclusive(&g_d8_lock);
    }
    return Orig<FnD8Reset>(dev, 14)(dev, pp);
}

HRESULT STDMETHODCALLTYPE Hook_D8Present(void* dev, const RECT* a, const RECT* b, HWND w, const RGNDATA* r)
{
    Depth d;
    if(d.outer)
        AmbxGameHooks::OnFrame();
    if(d.outer)
        D8Capture(dev);
    return Orig<FnD8Present>(dev, 15)(dev, a, b, w, r);
}

HRESULT STDMETHODCALLTYPE Hook_D8CreateDevice(void* d3d, UINT a, UINT t, HWND w, DWORD f, void* pp, void** out)
{
    const HRESULT hr = Orig<FnD8CreateDevice>(d3d, 15)(d3d, a, t, w, f, pp, out);
    if(SUCCEEDED(hr) && out && *out)
    {
        PatchSlot(*out, 2, (void*)&Hook_D8Release);
        PatchSlot(*out, 14, (void*)&Hook_D8Reset);
        PatchSlot(*out, 15, (void*)&Hook_D8Present);
        LogOnce(g_log_d8, "Direct3D 8 device hooked");
    }
    return hr;
}

/* ================================================= DXGI with Direct3D 10/11 */

std::atomic<bool> g_log_dxgi{false}, g_log_d12{false};

DXGI_FORMAT TypedFormat(DXGI_FORMAT f, Px& px)
{
    switch(f)
    {
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
        px = Px::BGRX8;
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        px = Px::BGRX8;
        return f;
    case DXGI_FORMAT_B8G8R8X8_TYPELESS:
    case DXGI_FORMAT_B8G8R8X8_UNORM:
        px = Px::BGRX8;
        return DXGI_FORMAT_B8G8R8X8_UNORM;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
        px = Px::RGBX8;
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        px = Px::RGBX8;
        return f;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
        px = Px::RGB10A2;
        return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        px = Px::RGBA16F;
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default:
        px = Px::None;
        return DXGI_FORMAT_UNKNOWN;
    }
}

/* Per swap chain: the back buffer is copied into a mip-mapped texture, the GPU
 * averages it down (GenerateMips), and a ~32-pixel mip goes to a ring of three
 * staging textures that are read two reads later without waiting. */
struct DxState
{
    IDXGISwapChain* sc = nullptr; /* key, no reference held */
    IUnknown* dev = nullptr;      /* the device this state's textures belong to */
    bool d3d10 = false;
    UINT w = 0, h = 0, sw = 0, sh = 0, level = 0;
    DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
    Px px = Px::None;
    IUnknown* mip = nullptr; /* ID3D11Texture2D / ID3D10Texture2D */
    IUnknown* srv = nullptr; /* ID3D11ShaderResourceView / ID3D10ShaderResourceView */
    IUnknown* stage[3]{};
    bool pending[3]{};
    unsigned tick = 0;
    DWORD last = 0;
    bool broken = false;
    void Free()
    {
        auto rel = [](IUnknown*& p) {
            if(p)
                p->Release();
            p = nullptr;
        };
        rel(srv);
        rel(mip);
        for(int i = 0; i < 3; ++i)
        {
            rel(stage[i]);
            pending[i] = false;
        }
        w = h = 0;
    }
};
DxState g_dx[4];
SRWLOCK g_dx_lock = SRWLOCK_INIT;

DxState* DxFind(IDXGISwapChain* sc, bool make)
{
    for(auto& s : g_dx)
        if(s.sc == sc)
            return &s;
    if(!make)
        return nullptr;
    /* A free place, else the one unused for longest: a swap chain that is gone. */
    const DWORD now = GetTickCount();
    DxState* use = &g_dx[0];
    for(auto& s : g_dx)
        if(use->sc && (!s.sc || now - s.last > now - use->last))
            use = &s;
    use->Free();
    *use = DxState{};
    use->sc = sc;
    return use;
}

void ChooseLevel(DxState* s)
{
    s->level = 0;
    UINT w = s->w, h = s->h;
    while((w > 64 || h > 64) && (w > 1 || h > 1))
    {
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
        ++s->level;
    }
    s->sw = w;
    s->sh = h;
}

void Dx11Capture(DxState* s, IDXGISwapChain* sc, ID3D11Device* dev)
{
    ID3D11Texture2D* bb = nullptr;
    if(FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb)) || !bb)
        return;
    D3D11_TEXTURE2D_DESC bd{};
    bb->GetDesc(&bd);
    ID3D11DeviceContext* ctx = nullptr;
    dev->GetImmediateContext(&ctx);
    if(s->mip && (s->w != bd.Width || s->h != bd.Height || s->dev != dev))
        s->Free();
    if(!s->mip)
    {
        s->fmt = TypedFormat(bd.Format, s->px);
        if(s->px == Px::None)
            s->broken = true;
        else
        {
            s->w = bd.Width, s->h = bd.Height, s->dev = dev;
            ChooseLevel(s);
            D3D11_TEXTURE2D_DESC md{};
            md.Width = s->w, md.Height = s->h, md.MipLevels = s->level + 1, md.ArraySize = 1;
            md.Format = s->fmt, md.SampleDesc.Count = 1, md.Usage = D3D11_USAGE_DEFAULT;
            md.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            md.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
            ID3D11Texture2D* mip = nullptr;
            ID3D11ShaderResourceView* srv = nullptr;
            if(SUCCEEDED(dev->CreateTexture2D(&md, nullptr, &mip))
               && SUCCEEDED(dev->CreateShaderResourceView(mip, nullptr, &srv)))
            {
                s->mip = mip, s->srv = srv;
                D3D11_TEXTURE2D_DESC sd{};
                sd.Width = s->sw, sd.Height = s->sh, sd.MipLevels = 1, sd.ArraySize = 1, sd.Format = s->fmt;
                sd.SampleDesc.Count = 1, sd.Usage = D3D11_USAGE_STAGING, sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                for(int i = 0; i < 3; ++i)
                {
                    ID3D11Texture2D* st = nullptr;
                    if(FAILED(dev->CreateTexture2D(&sd, nullptr, &st)))
                        s->broken = true;
                    s->stage[i] = st;
                }
            }
            else
            {
                if(mip)
                    mip->Release();
                s->broken = true;
            }
            if(s->broken)
                s->Free();
        }
    }
    if(s->mip && ctx)
    {
        const unsigned t = s->tick++;
        const int wr = (int)(t % 3), rd = (int)((t + 1) % 3);
        if(s->pending[rd])
        {
            auto* st = static_cast<ID3D11Texture2D*>(s->stage[rd]);
            D3D11_MAPPED_SUBRESOURCE m{};
            const HRESULT hr = ctx->Map(st, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
            if(SUCCEEDED(hr))
            {
                Small sm;
                Downsample(s->px, static_cast<const std::uint8_t*>(m.pData), (int)m.RowPitch, (int)s->sw,
                           (int)s->sh, sm);
                ctx->Unmap(st, 0);
                Submit(sm);
                StartBase(s->d3d10 ? "Direct3D 10" : "Direct3D 11");
                s->pending[rd] = false;
            }
            else if(hr != DXGI_ERROR_WAS_STILL_DRAWING)
                s->pending[rd] = false;
        }
        if(!s->pending[wr])
        {
            auto* mip = static_cast<ID3D11Texture2D*>(s->mip);
            if(bd.SampleDesc.Count > 1)
                ctx->ResolveSubresource(mip, 0, bb, 0, s->fmt);
            else
                ctx->CopySubresourceRegion(mip, 0, 0, 0, 0, bb, 0, nullptr);
            ctx->GenerateMips(static_cast<ID3D11ShaderResourceView*>(s->srv));
            ctx->CopySubresourceRegion(static_cast<ID3D11Texture2D*>(s->stage[wr]), 0, 0, 0, 0, mip, s->level,
                                       nullptr);
            s->pending[wr] = true;
        }
    }
    if(ctx)
        ctx->Release();
    bb->Release();
}

void Dx10Capture(DxState* s, IDXGISwapChain* sc, ID3D10Device* dev)
{
    ID3D10Texture2D* bb = nullptr;
    if(FAILED(sc->GetBuffer(0, __uuidof(ID3D10Texture2D), (void**)&bb)) || !bb)
        return;
    D3D10_TEXTURE2D_DESC bd{};
    bb->GetDesc(&bd);
    if(s->mip && (s->w != bd.Width || s->h != bd.Height || s->dev != dev))
        s->Free();
    if(!s->mip)
    {
        s->fmt = TypedFormat(bd.Format, s->px);
        if(s->px == Px::None)
            s->broken = true;
        else
        {
            s->w = bd.Width, s->h = bd.Height, s->dev = dev, s->d3d10 = true;
            ChooseLevel(s);
            D3D10_TEXTURE2D_DESC md{};
            md.Width = s->w, md.Height = s->h, md.MipLevels = s->level + 1, md.ArraySize = 1;
            md.Format = s->fmt, md.SampleDesc.Count = 1, md.Usage = D3D10_USAGE_DEFAULT;
            md.BindFlags = D3D10_BIND_SHADER_RESOURCE | D3D10_BIND_RENDER_TARGET;
            md.MiscFlags = D3D10_RESOURCE_MISC_GENERATE_MIPS;
            ID3D10Texture2D* mip = nullptr;
            ID3D10ShaderResourceView* srv = nullptr;
            if(SUCCEEDED(dev->CreateTexture2D(&md, nullptr, &mip))
               && SUCCEEDED(dev->CreateShaderResourceView(mip, nullptr, &srv)))
            {
                s->mip = mip, s->srv = srv;
                D3D10_TEXTURE2D_DESC sd{};
                sd.Width = s->sw, sd.Height = s->sh, sd.MipLevels = 1, sd.ArraySize = 1, sd.Format = s->fmt;
                sd.SampleDesc.Count = 1, sd.Usage = D3D10_USAGE_STAGING, sd.CPUAccessFlags = D3D10_CPU_ACCESS_READ;
                for(int i = 0; i < 3; ++i)
                {
                    ID3D10Texture2D* st = nullptr;
                    if(FAILED(dev->CreateTexture2D(&sd, nullptr, &st)))
                        s->broken = true;
                    s->stage[i] = st;
                }
            }
            else
            {
                if(mip)
                    mip->Release();
                s->broken = true;
            }
            if(s->broken)
                s->Free();
        }
    }
    if(s->mip)
    {
        const unsigned t = s->tick++;
        const int wr = (int)(t % 3), rd = (int)((t + 1) % 3);
        if(s->pending[rd])
        {
            auto* st = static_cast<ID3D10Texture2D*>(s->stage[rd]);
            D3D10_MAPPED_TEXTURE2D m{};
            const HRESULT hr = st->Map(0, D3D10_MAP_READ, D3D10_MAP_FLAG_DO_NOT_WAIT, &m);
            if(SUCCEEDED(hr))
            {
                Small sm;
                Downsample(s->px, static_cast<const std::uint8_t*>(m.pData), (int)m.RowPitch, (int)s->sw,
                           (int)s->sh, sm);
                st->Unmap(0);
                Submit(sm);
                StartBase("Direct3D 10");
                s->pending[rd] = false;
            }
            else if(hr != DXGI_ERROR_WAS_STILL_DRAWING)
                s->pending[rd] = false;
        }
        if(!s->pending[wr])
        {
            auto* mip = static_cast<ID3D10Texture2D*>(s->mip);
            if(bd.SampleDesc.Count > 1)
                dev->ResolveSubresource(mip, 0, bb, 0, s->fmt);
            else
                dev->CopySubresourceRegion(mip, 0, 0, 0, 0, bb, 0, nullptr);
            dev->GenerateMips(static_cast<ID3D10ShaderResourceView*>(s->srv));
            dev->CopySubresourceRegion(static_cast<ID3D10Texture2D*>(s->stage[wr]), 0, 0, 0, 0, mip, s->level,
                                       nullptr);
            s->pending[wr] = true;
        }
    }
    bb->Release();
}

void DxCapture(IDXGISwapChain* sc)
{
    if(!Live())
        return;
    Own own;
    AcquireSRWLockExclusive(&g_dx_lock);
    DxState* s = DxFind(sc, true);
    if(s && !s->broken && Due(s->last, 40))
    {
        ID3D11Device* d11 = nullptr;
        ID3D10Device* d10 = nullptr;
        if(SUCCEEDED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&d11)) && d11)
        {
            Dx11Capture(s, sc, d11);
            d11->Release();
        }
        else if(SUCCEEDED(sc->GetDevice(__uuidof(ID3D10Device), (void**)&d10)) && d10)
        {
            Dx10Capture(s, sc, d10);
            d10->Release();
        }
        else
        {
            s->broken = true; /* Direct3D 12 (a queue, not a device): not read */
            LogOnce(g_log_d12, "DXGI swap chain without a Direct3D 10/11 device (Direct3D 12): not read");
        }
    }
    ReleaseSRWLockExclusive(&g_dx_lock);
}

using FnScPresent = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using FnScPresent1 = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using FnScResize = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

HRESULT STDMETHODCALLTYPE Hook_ScPresent(IDXGISwapChain* sc, UINT sync, UINT flags)
{
    Depth d;
    if(d.outer)
        AmbxGameHooks::OnFrame();
    if(d.outer && !(flags & DXGI_PRESENT_TEST))
        DxCapture(sc);
    return Orig<FnScPresent>(sc, 8)(sc, sync, flags);
}

HRESULT STDMETHODCALLTYPE Hook_ScPresent1(IDXGISwapChain1* sc, UINT sync, UINT flags,
                                          const DXGI_PRESENT_PARAMETERS* p)
{
    Depth d;
    if(d.outer)
        AmbxGameHooks::OnFrame();
    if(d.outer && !(flags & DXGI_PRESENT_TEST))
        DxCapture(sc);
    return Orig<FnScPresent1>(sc, 22)(sc, sync, flags, p);
}

HRESULT STDMETHODCALLTYPE Hook_ScResize(IDXGISwapChain* sc, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT fl)
{
    AcquireSRWLockExclusive(&g_dx_lock);
    if(DxState* s = DxFind(sc, false))
    {
        s->Free();
        s->broken = false;
    }
    ReleaseSRWLockExclusive(&g_dx_lock);
    return Orig<FnScResize>(sc, 13)(sc, n, w, h, f, fl);
}

void HookSwapChain(IUnknown* obj)
{
    IDXGISwapChain* sc = nullptr;
    if(!obj || FAILED(obj->QueryInterface(__uuidof(IDXGISwapChain), (void**)&sc)) || !sc)
        return;
    PatchSlot(sc, 8, (void*)&Hook_ScPresent);
    PatchSlot(sc, 13, (void*)&Hook_ScResize);
    IDXGISwapChain1* sc1 = nullptr;
    if(SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&sc1)) && sc1)
    {
        PatchSlot(sc1, 22, (void*)&Hook_ScPresent1);
        sc1->Release();
    }
    sc->Release();
    LogOnce(g_log_dxgi, "DXGI swap chain hooked");
}

using FnCreateSwapChain = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*,
                                                      IDXGISwapChain**);
using FnCreateSwapChainForHwnd = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, HWND,
                                                             const DXGI_SWAP_CHAIN_DESC1*,
                                                             const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*,
                                                             IDXGISwapChain1**);

HRESULT STDMETHODCALLTYPE Hook_CreateSwapChain(IDXGIFactory* f, IUnknown* dev, DXGI_SWAP_CHAIN_DESC* d,
                                               IDXGISwapChain** out)
{
    const HRESULT hr = Orig<FnCreateSwapChain>(f, 10)(f, dev, d, out);
    if(SUCCEEDED(hr) && out)
        HookSwapChain(*out);
    return hr;
}

HRESULT STDMETHODCALLTYPE Hook_CreateSwapChainForHwnd(IDXGIFactory2* f, IUnknown* dev, HWND w,
                                                      const DXGI_SWAP_CHAIN_DESC1* d,
                                                      const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs, IDXGIOutput* o,
                                                      IDXGISwapChain1** out)
{
    const HRESULT hr = Orig<FnCreateSwapChainForHwnd>(f, 15)(f, dev, w, d, fs, o, out);
    if(SUCCEEDED(hr) && out)
        HookSwapChain(*out);
    return hr;
}

void HookFactory(IUnknown* obj)
{
    IDXGIFactory* f = nullptr;
    if(!obj || FAILED(obj->QueryInterface(__uuidof(IDXGIFactory), (void**)&f)) || !f)
        return;
    PatchSlot(f, 10, (void*)&Hook_CreateSwapChain);
    IDXGIFactory2* f2 = nullptr;
    if(SUCCEEDED(f->QueryInterface(__uuidof(IDXGIFactory2), (void**)&f2)) && f2)
    {
        PatchSlot(f2, 15, (void*)&Hook_CreateSwapChainForHwnd);
        f2->Release();
    }
    f->Release();
}

/* A device made without a swap chain: the game asks its adapter for the factory
 * and makes the swap chain there. */
void HookFactoryOfDevice(IUnknown* dev)
{
    IDXGIDevice* dd = nullptr;
    if(!dev || FAILED(dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dd)) || !dd)
        return;
    IDXGIAdapter* ad = nullptr;
    if(SUCCEEDED(dd->GetAdapter(&ad)) && ad)
    {
        IDXGIFactory* f = nullptr;
        if(SUCCEEDED(ad->GetParent(__uuidof(IDXGIFactory), (void**)&f)) && f)
        {
            HookFactory(f);
            f->Release();
        }
        ad->Release();
    }
    dd->Release();
}

/* ================================================================== OpenGL */

std::atomic<bool> g_log_gl{false};

using GLenum = unsigned int;
using GLint = int;
using GLuint = unsigned int;
using FnGlGetIntegerv = void(WINAPI*)(GLenum, GLint*);
using FnGlPixelStorei = void(WINAPI*)(GLenum, GLint);
using FnGlReadBuffer = void(WINAPI*)(GLenum);
using FnGlReadPixels = void(WINAPI*)(GLint, GLint, int, int, GLenum, GLenum, void*);
using FnGlGetString = const unsigned char*(WINAPI*)(GLenum);
using FnGlBind = void(WINAPI*)(GLenum, GLuint);
using FnWglGetProcAddress = PROC(WINAPI*)(LPCSTR);
using FnWglGetCurrentContext = HGLRC(WINAPI*)();

struct Gl
{
    bool loaded = false;
    bool ok = false; /* every function found */
    FnGlGetIntegerv GetIntegerv = nullptr;
    FnGlPixelStorei PixelStorei = nullptr;
    FnGlReadBuffer ReadBuffer = nullptr;
    FnGlReadPixels ReadPixels = nullptr;
    FnGlGetString GetString = nullptr;
    FnWglGetProcAddress WglGetProcAddress = nullptr;
    FnWglGetCurrentContext WglGetCurrentContext = nullptr;
} g_gl;

struct GlCtx
{
    HGLRC rc = nullptr;
    bool checked = false;
    bool fbo = false;     /* GL 3.0 / ARB_framebuffer_object: separate read framebuffer */
    bool fbo_ext = false; /* EXT_framebuffer_object only */
    bool pbo = false;
    FnGlBind BindFramebuffer = nullptr;
    FnGlBind BindBuffer = nullptr;
};
GlCtx g_glctx[4];
DWORD g_gl_last = 0;
SRWLOCK g_gl_lock = SRWLOCK_INIT;

bool GlLoad()
{
    if(g_gl.loaded)
        return g_gl.ok;
    g_gl.loaded = true;
    HMODULE gl = GetModuleHandleW(L"opengl32.dll");
    if(!gl)
        return false;
    g_gl.GetIntegerv = (FnGlGetIntegerv)GetProcAddress(gl, "glGetIntegerv");
    g_gl.PixelStorei = (FnGlPixelStorei)GetProcAddress(gl, "glPixelStorei");
    g_gl.ReadBuffer = (FnGlReadBuffer)GetProcAddress(gl, "glReadBuffer");
    g_gl.ReadPixels = (FnGlReadPixels)GetProcAddress(gl, "glReadPixels");
    g_gl.GetString = (FnGlGetString)GetProcAddress(gl, "glGetString");
    g_gl.WglGetProcAddress = (FnWglGetProcAddress)GetProcAddress(gl, "wglGetProcAddress");
    g_gl.WglGetCurrentContext = (FnWglGetCurrentContext)GetProcAddress(gl, "wglGetCurrentContext");
    g_gl.ok = g_gl.GetIntegerv && g_gl.ReadPixels && g_gl.PixelStorei && g_gl.ReadBuffer && g_gl.GetString
              && g_gl.WglGetCurrentContext;
    return g_gl.ok;
}

bool HasExt(const char* all, const char* name)
{
    if(!all)
        return false;
    const size_t n = std::strlen(name);
    for(const char* p = all; (p = std::strstr(p, name)) != nullptr; p += n)
        if((p == all || p[-1] == ' ') && (p[n] == ' ' || p[n] == 0))
            return true;
    return false;
}

GlCtx* GlContext(HGLRC rc)
{
    GlCtx* c = nullptr;
    for(auto& x : g_glctx)
        if(x.rc == rc)
            c = &x;
    if(!c)
    {
        static int s_next = 0;
        c = &g_glctx[s_next++ % 4];
        *c = GlCtx{};
        c->rc = rc;
    }
    if(!c->checked)
    {
        /* Only ask for what this context knows, so the game's glGetError never
         * sees an error of ours (glGetError itself is never called here). */
        c->checked = true;
        const char* ver = (const char*)g_gl.GetString(0x1F02 /* GL_VERSION */);
        const int major = ver ? std::atoi(ver) : 1;
        auto proc = [](const char* n) {
            return g_gl.WglGetProcAddress ? (FnGlBind)g_gl.WglGetProcAddress(n) : nullptr;
        };
        if(major >= 3)
        {
            c->fbo = c->pbo = true;
        }
        else
        {
            const char* ext = (const char*)g_gl.GetString(0x1F03 /* GL_EXTENSIONS */);
            c->fbo = HasExt(ext, "GL_ARB_framebuffer_object");
            c->fbo_ext = !c->fbo && HasExt(ext, "GL_EXT_framebuffer_object");
            c->pbo = major >= 2 && (HasExt(ext, "GL_ARB_pixel_buffer_object") || HasExt(ext, "GL_EXT_pixel_buffer_object"));
            c->pbo = c->pbo || HasExt(ext, "GL_ARB_pixel_buffer_object");
        }
        if(c->fbo)
            c->BindFramebuffer = proc("glBindFramebuffer");
        else if(c->fbo_ext)
            c->BindFramebuffer = proc("glBindFramebufferEXT");
        if(c->pbo)
        {
            c->BindBuffer = proc("glBindBuffer");
            if(!c->BindBuffer)
                c->BindBuffer = proc("glBindBufferARB");
        }
        if(!c->BindFramebuffer)
            c->fbo = c->fbo_ext = false;
        if(!c->BindBuffer)
            c->pbo = false;
    }
    return c;
}

/* Read 18 rows of the back buffer as it is about to be shown (a short wait for
 * the GPU, 15 times a second), with every pack / read state put back after. */
void GlCapture(HDC hdc)
{
    if(!Live())
        return;
    AcquireSRWLockExclusive(&g_gl_lock);
    if(!Due(g_gl_last, 66) || !GlLoad())
    {
        ReleaseSRWLockExclusive(&g_gl_lock);
        return;
    }
    HGLRC rc = g_gl.WglGetCurrentContext();
    HWND wnd = WindowFromDC(hdc);
    RECT cr{};
    if(!rc || !wnd || !GetClientRect(wnd, &cr) || cr.right <= 0 || cr.bottom <= 0 || IsIconic(wnd))
    {
        ReleaseSRWLockExclusive(&g_gl_lock);
        return;
    }
    const int w = cr.right, h = cr.bottom;
    GlCtx* c = GlContext(rc);

    PIXELFORMATDESCRIPTOR pfd{};
    const int pf = GetPixelFormat(hdc);
    const bool dbl = pf > 0 && DescribePixelFormat(hdc, pf, sizeof(pfd), &pfd) && (pfd.dwFlags & PFD_DOUBLEBUFFER);

    GLint pack[6]{}, read_buf = 0, pbo = 0, fb = 0;
    for(int i = 0; i < 6; ++i)
        g_gl.GetIntegerv(0x0D00 + i, &pack[i]); /* SWAP_BYTES LSB_FIRST ROW_LENGTH SKIP_ROWS SKIP_PIXELS ALIGNMENT */
    g_gl.GetIntegerv(0x0C02 /* GL_READ_BUFFER */, &read_buf);
    if(c->pbo)
        g_gl.GetIntegerv(0x88ED /* GL_PIXEL_PACK_BUFFER_BINDING */, &pbo);
    if(c->fbo)
        g_gl.GetIntegerv(0x8CAA /* GL_READ_FRAMEBUFFER_BINDING */, &fb);
    else if(c->fbo_ext)
        g_gl.GetIntegerv(0x8CA6 /* GL_FRAMEBUFFER_BINDING_EXT */, &fb);

    for(int i = 0; i < 5; ++i)
        g_gl.PixelStorei(0x0D00 + i, 0);
    g_gl.PixelStorei(0x0D05, 4);
    if(pbo)
        c->BindBuffer(0x88EB /* GL_PIXEL_PACK_BUFFER */, 0);
    if(fb)
        c->BindFramebuffer(c->fbo ? 0x8CA8 /* GL_READ_FRAMEBUFFER */ : 0x8D40 /* GL_FRAMEBUFFER_EXT */, 0);
    g_gl.ReadBuffer(dbl ? 0x0405 /* GL_BACK */ : 0x0404 /* GL_FRONT */);

    static std::uint8_t s_row[8192 * 4];
    const int rw = w > 8192 ? 8192 : w;
    Small sm;
    sm.w = kSmallW;
    sm.h = kSmallH;
    for(int sy = 0; sy < kSmallH; ++sy)
    {
        const int top = (int)((sy + 0.5f) * h / kSmallH);
        g_gl.ReadPixels(0, h - 1 - top, rw, 1, 0x1908 /* GL_RGBA */, 0x1401 /* GL_UNSIGNED_BYTE */, s_row);
        for(int sx = 0; sx < kSmallW; ++sx)
        {
            const int x0 = sx * rw / kSmallW, x1 = (sx + 1) * rw / kSmallW;
            const int step = (x1 - x0) > 16 ? (x1 - x0) / 16 : 1;
            double r = 0, g = 0, b = 0;
            int n = 0;
            for(int x = x0; x < x1; x += step, ++n)
                r += s_row[x * 4], g += s_row[x * 4 + 1], b += s_row[x * 4 + 2];
            if(n)
                sm.Set(sx, sy, (float)(r / n / 255.0), (float)(g / n / 255.0), (float)(b / n / 255.0));
        }
    }

    g_gl.ReadBuffer((GLenum)read_buf);
    if(fb)
        c->BindFramebuffer(c->fbo ? 0x8CA8 : 0x8D40, (GLuint)fb);
    if(pbo)
        c->BindBuffer(0x88EB, (GLuint)pbo);
    for(int i = 0; i < 6; ++i)
        g_gl.PixelStorei(0x0D00 + i, pack[i]);
    ReleaseSRWLockExclusive(&g_gl_lock);

    Submit(sm);
    StartBase("OpenGL");
    LogOnce(g_log_gl, "OpenGL swap hooked");
}

/* =========================================================== import hooks */

enum Family : unsigned
{
    FamD3D9 = 1,
    FamD3D8 = 2,
    FamDxgi = 4,
    FamD3D11 = 8,
    FamD3D10 = 16,
    FamGl = 32,
    FamGdi = 64,
    FamKernel = 128,
    FamXInput = 256,
};

enum HookIdx
{
    HDirect3DCreate9,
    HDirect3DCreate9Ex,
    HDirect3DCreate8,
    HCreateDXGIFactory,
    HCreateDXGIFactory1,
    HCreateDXGIFactory2,
    HD3D11CreateDevice,
    HD3D11CreateDeviceAndSwapChain,
    HD3D10CreateDevice,
    HD3D10CreateDeviceAndSwapChain,
    HD3D10CreateDevice1,
    HD3D10CreateDeviceAndSwapChain1,
    HWglSwapBuffers,
    HWglSwapLayerBuffers,
    HSwapBuffers,
    HGetProcAddress,
    HGetModuleHandleA,
    HXInputSetState,
    HCount
};

/* The function each import slot held before we patched it (first one seen). */
std::atomic<void*> g_orig[HCount];

template<class Fn> Fn Real(int i)
{
    return reinterpret_cast<Fn>(g_orig[i].load());
}

IDirect3D9* WINAPI Hook_Direct3DCreate9(UINT sdk)
{
    IDirect3D9* d = Real<IDirect3D9*(WINAPI*)(UINT)>(HDirect3DCreate9)(sdk);
    if(d)
        PatchSlot(d, 16, (void*)&Hook_D9CreateDevice);
    return d;
}

HRESULT WINAPI Hook_Direct3DCreate9Ex(UINT sdk, IDirect3D9Ex** out)
{
    const HRESULT hr = Real<HRESULT(WINAPI*)(UINT, IDirect3D9Ex**)>(HDirect3DCreate9Ex)(sdk, out);
    if(SUCCEEDED(hr) && out && *out)
    {
        PatchSlot(*out, 16, (void*)&Hook_D9CreateDevice);
        PatchSlot(*out, 20, (void*)&Hook_D9CreateDeviceEx);
    }
    return hr;
}

void* WINAPI Hook_Direct3DCreate8(UINT sdk)
{
    void* d = Real<void*(WINAPI*)(UINT)>(HDirect3DCreate8)(sdk);
    if(d)
        PatchSlot(d, 15, (void*)&Hook_D8CreateDevice);
    return d;
}

HRESULT WINAPI Hook_CreateDXGIFactory(REFIID riid, void** out)
{
    const HRESULT hr = Real<HRESULT(WINAPI*)(REFIID, void**)>(HCreateDXGIFactory)(riid, out);
    if(SUCCEEDED(hr) && out)
        HookFactory(static_cast<IUnknown*>(*out));
    return hr;
}

HRESULT WINAPI Hook_CreateDXGIFactory1(REFIID riid, void** out)
{
    const HRESULT hr = Real<HRESULT(WINAPI*)(REFIID, void**)>(HCreateDXGIFactory1)(riid, out);
    if(SUCCEEDED(hr) && out)
        HookFactory(static_cast<IUnknown*>(*out));
    return hr;
}

HRESULT WINAPI Hook_CreateDXGIFactory2(UINT flags, REFIID riid, void** out)
{
    const HRESULT hr = Real<HRESULT(WINAPI*)(UINT, REFIID, void**)>(HCreateDXGIFactory2)(flags, riid, out);
    if(SUCCEEDED(hr) && out)
        HookFactory(static_cast<IUnknown*>(*out));
    return hr;
}

HRESULT WINAPI Hook_D3D11CreateDevice(IDXGIAdapter* a, D3D_DRIVER_TYPE t, HMODULE sw, UINT f,
                                      const D3D_FEATURE_LEVEL* fl, UINT nfl, UINT sdk, ID3D11Device** dev,
                                      D3D_FEATURE_LEVEL* got, ID3D11DeviceContext** ctx)
{
    using Fn = HRESULT(WINAPI*)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
                                ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
    const HRESULT hr = Real<Fn>(HD3D11CreateDevice)(a, t, sw, f, fl, nfl, sdk, dev, got, ctx);
    if(SUCCEEDED(hr) && dev && *dev)
        HookFactoryOfDevice(*dev);
    return hr;
}

HRESULT WINAPI Hook_D3D11CreateDeviceAndSwapChain(IDXGIAdapter* a, D3D_DRIVER_TYPE t, HMODULE sw, UINT f,
                                                  const D3D_FEATURE_LEVEL* fl, UINT nfl, UINT sdk,
                                                  const DXGI_SWAP_CHAIN_DESC* scd, IDXGISwapChain** sc,
                                                  ID3D11Device** dev, D3D_FEATURE_LEVEL* got,
                                                  ID3D11DeviceContext** ctx)
{
    using Fn = HRESULT(WINAPI*)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
                                const DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**, ID3D11Device**, D3D_FEATURE_LEVEL*,
                                ID3D11DeviceContext**);
    const HRESULT hr = Real<Fn>(HD3D11CreateDeviceAndSwapChain)(a, t, sw, f, fl, nfl, sdk, scd, sc, dev, got, ctx);
    if(SUCCEEDED(hr))
    {
        if(sc && *sc)
            HookSwapChain(*sc);
        if(dev && *dev)
            HookFactoryOfDevice(*dev);
    }
    return hr;
}

HRESULT WINAPI Hook_D3D10CreateDevice(IDXGIAdapter* a, D3D10_DRIVER_TYPE t, HMODULE sw, UINT f, UINT sdk,
                                      ID3D10Device** dev)
{
    using Fn = HRESULT(WINAPI*)(IDXGIAdapter*, D3D10_DRIVER_TYPE, HMODULE, UINT, UINT, ID3D10Device**);
    const HRESULT hr = Real<Fn>(HD3D10CreateDevice)(a, t, sw, f, sdk, dev);
    if(SUCCEEDED(hr) && dev && *dev)
        HookFactoryOfDevice(*dev);
    return hr;
}

HRESULT WINAPI Hook_D3D10CreateDeviceAndSwapChain(IDXGIAdapter* a, D3D10_DRIVER_TYPE t, HMODULE sw, UINT f,
                                                  UINT sdk, DXGI_SWAP_CHAIN_DESC* scd, IDXGISwapChain** sc,
                                                  ID3D10Device** dev)
{
    using Fn = HRESULT(WINAPI*)(IDXGIAdapter*, D3D10_DRIVER_TYPE, HMODULE, UINT, UINT, DXGI_SWAP_CHAIN_DESC*,
                                IDXGISwapChain**, ID3D10Device**);
    const HRESULT hr = Real<Fn>(HD3D10CreateDeviceAndSwapChain)(a, t, sw, f, sdk, scd, sc, dev);
    if(SUCCEEDED(hr))
    {
        if(sc && *sc)
            HookSwapChain(*sc);
        if(dev && *dev)
            HookFactoryOfDevice(*dev);
    }
    return hr;
}

HRESULT WINAPI Hook_D3D10CreateDevice1(IDXGIAdapter* a, D3D10_DRIVER_TYPE t, HMODULE sw, UINT f,
                                       D3D10_FEATURE_LEVEL1 fl, UINT sdk, ID3D10Device1** dev)
{
    using Fn = HRESULT(WINAPI*)(IDXGIAdapter*, D3D10_DRIVER_TYPE, HMODULE, UINT, D3D10_FEATURE_LEVEL1, UINT,
                                ID3D10Device1**);
    const HRESULT hr = Real<Fn>(HD3D10CreateDevice1)(a, t, sw, f, fl, sdk, dev);
    if(SUCCEEDED(hr) && dev && *dev)
        HookFactoryOfDevice(*dev);
    return hr;
}

HRESULT WINAPI Hook_D3D10CreateDeviceAndSwapChain1(IDXGIAdapter* a, D3D10_DRIVER_TYPE t, HMODULE sw, UINT f,
                                                   D3D10_FEATURE_LEVEL1 fl, UINT sdk, DXGI_SWAP_CHAIN_DESC* scd,
                                                   IDXGISwapChain** sc, ID3D10Device1** dev)
{
    using Fn = HRESULT(WINAPI*)(IDXGIAdapter*, D3D10_DRIVER_TYPE, HMODULE, UINT, D3D10_FEATURE_LEVEL1, UINT,
                                DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**, ID3D10Device1**);
    const HRESULT hr = Real<Fn>(HD3D10CreateDeviceAndSwapChain1)(a, t, sw, f, fl, sdk, scd, sc, dev);
    if(SUCCEEDED(hr))
    {
        if(sc && *sc)
            HookSwapChain(*sc);
        if(dev && *dev)
            HookFactoryOfDevice(*dev);
    }
    return hr;
}

BOOL WINAPI Hook_WglSwapBuffers(HDC dc)
{
    Depth d;
    if(d.outer)
        AmbxGameHooks::OnFrame();
    if(d.outer)
        GlCapture(dc);
    return Real<BOOL(WINAPI*)(HDC)>(HWglSwapBuffers)(dc);
}

BOOL WINAPI Hook_WglSwapLayerBuffers(HDC dc, UINT planes)
{
    Depth d;
    if(d.outer)
        AmbxGameHooks::OnFrame();
    if(d.outer && (planes & 1 /* WGL_SWAP_MAIN_PLANE */))
        GlCapture(dc);
    return Real<BOOL(WINAPI*)(HDC, UINT)>(HWglSwapLayerBuffers)(dc, planes);
}

BOOL WINAPI Hook_SwapBuffers(HDC dc)
{
    Depth d;
    if(d.outer)
        AmbxGameHooks::OnFrame();
    if(d.outer)
        GlCapture(dc);
    return Real<BOOL(WINAPI*)(HDC)>(HSwapBuffers)(dc);
}

FARPROC WINAPI Hook_GetProcAddress(HMODULE m, LPCSTR name);

/* Philips' FXGen files a game may look for to see whether FXGen is running
 * (Far Cry's amBX mod: Fx007.dll, else LoadLibInterceptor + amBX_InterfacesCOM +
 * an interceptor). A game that looks wants that light under its own. */
bool IsFxGenName(const char* b)
{
    static const char* const k[] = {"LoadLibInterceptor.dll", "amBX_InterfacesCOM.dll", "OpenGLInterceptor.dll",
                                    "Dx8Interceptor.dll",     "Dx9Interceptor.dll",     "Dx10Interceptor.dll",
                                    "DX11Interceptor.dll",    "FxMeanColor.dll",        "amBXFxGen.exe"};
    for(const char* n : k)
        if(_stricmp(b, n) == 0)
            return true;
    /* Fx001.dll … Fx099.dll: the per-game plug-ins */
    return (b[0] == 'F' || b[0] == 'f') && (b[1] == 'X' || b[1] == 'x') && b[2] >= '0' && b[2] <= '9'
           && b[3] >= '0' && b[3] <= '9' && b[4] >= '0' && b[4] <= '9' && (b[5] == 0 || _stricmp(b + 5, ".dll") == 0);
}

HMODULE WINAPI Hook_GetModuleHandleA(LPCSTR name)
{
    if(name)
    {
        const char* b = std::strrchr(name, '\\');
        b = b ? b + 1 : name;
        if(IsFxGenName(b))
        {
            Activate(b);
            return g_self; /* found: the base light here is that FXGen */
        }
    }
    return GetModuleHandleA(name);
}

/* XINPUT_VIBRATION, so the shim needs no XInput header or DLL. */
struct PadMotors
{
    WORD left, right;
};

DWORD WINAPI Hook_XInputSetState(DWORD pad, PadMotors* m)
{
    /* A game with amBX of its own sends its rumble there already. */
    if(m && !g_ambx_opened.load(std::memory_order_relaxed))
        AmbxGameHooks::PadRumble(pad, m->left, m->right);
    return Real<DWORD(WINAPI*)(DWORD, PadMotors*)>(HXInputSetState)(pad, m);
}

struct ImportHook
{
    const char* name;
    unsigned family;
    void* hook;
};

const ImportHook g_hooks[HCount] = {
    {"Direct3DCreate9", FamD3D9, (void*)&Hook_Direct3DCreate9},
    {"Direct3DCreate9Ex", FamD3D9, (void*)&Hook_Direct3DCreate9Ex},
    {"Direct3DCreate8", FamD3D8, (void*)&Hook_Direct3DCreate8},
    {"CreateDXGIFactory", FamDxgi, (void*)&Hook_CreateDXGIFactory},
    {"CreateDXGIFactory1", FamDxgi, (void*)&Hook_CreateDXGIFactory1},
    {"CreateDXGIFactory2", FamDxgi, (void*)&Hook_CreateDXGIFactory2},
    {"D3D11CreateDevice", FamD3D11, (void*)&Hook_D3D11CreateDevice},
    {"D3D11CreateDeviceAndSwapChain", FamD3D11, (void*)&Hook_D3D11CreateDeviceAndSwapChain},
    {"D3D10CreateDevice", FamD3D10, (void*)&Hook_D3D10CreateDevice},
    {"D3D10CreateDeviceAndSwapChain", FamD3D10, (void*)&Hook_D3D10CreateDeviceAndSwapChain},
    {"D3D10CreateDevice1", FamD3D10, (void*)&Hook_D3D10CreateDevice1},
    {"D3D10CreateDeviceAndSwapChain1", FamD3D10, (void*)&Hook_D3D10CreateDeviceAndSwapChain1},
    {"wglSwapBuffers", FamGl, (void*)&Hook_WglSwapBuffers},
    {"wglSwapLayerBuffers", FamGl, (void*)&Hook_WglSwapLayerBuffers},
    {"SwapBuffers", FamGdi, (void*)&Hook_SwapBuffers},
    {"GetProcAddress", FamKernel, (void*)&Hook_GetProcAddress},
    {"GetModuleHandleA", FamKernel, (void*)&Hook_GetModuleHandleA},
    {"XInputSetState", FamXInput, (void*)&Hook_XInputSetState},
};

unsigned FamilyOf(const char* dll)
{
    static const struct
    {
        const char* name;
        unsigned fam;
    } k[] = {{"d3d9.dll", FamD3D9},     {"d3d8.dll", FamD3D8},       {"dxgi.dll", FamDxgi},
             {"d3d11.dll", FamD3D11},   {"d3d10.dll", FamD3D10},     {"d3d10_1.dll", FamD3D10},
             {"d3d10core.dll", FamD3D10}, {"opengl32.dll", FamGl},   {"gdi32.dll", FamGdi},
             {"kernel32.dll", FamKernel}, {"kernelbase.dll", FamKernel}};
    for(const auto& e : k)
        if(_stricmp(dll, e.name) == 0)
            return e.fam;
    if(_strnicmp(dll, "api-ms-win-core-libraryloader-", 30) == 0)
        return FamKernel;
    if(_strnicmp(dll, "xinput", 6) == 0)
        return FamXInput;
    return 0;
}

int IndexOf(const char* fn, unsigned fam)
{
    for(int i = 0; i < HCount; ++i)
        if((g_hooks[i].family & fam) && std::strcmp(g_hooks[i].name, fn) == 0)
            return i;
    return -1;
}

/** Claim hook i for a slot holding `cur`: the first real function seen wins; a
 *  slot that holds another one (a proxy DLL such as ReShade's own d3d9) is left
 *  alone, so a proxy's call on to the system DLL never loops back through us. */
void* Claim(int i, void* cur)
{
    if(i < 0 || !cur)
        return nullptr;
    if(cur == g_hooks[i].hook)
        return nullptr;
    void* expected = nullptr;
    if(!g_orig[i].compare_exchange_strong(expected, cur) && expected != cur)
        return nullptr;
    return g_hooks[i].hook;
}

FARPROC WINAPI Hook_GetProcAddress(HMODULE m, LPCSTR name)
{
    FARPROC p = GetProcAddress(m, name);
    /* By number: how games that find XInput at run time often ask for it. */
    if(p && g_enabled && (reinterpret_cast<ULONG_PTR>(name) >> 16) == 0)
    {
        if(p == GetProcAddress(m, g_hooks[HXInputSetState].name)
           && (Claim(HXInputSetState, (void*)p) || g_orig[HXInputSetState].load() == (void*)p))
            return (FARPROC)g_hooks[HXInputSetState].hook;
        return p;
    }
    if(p && g_enabled && (reinterpret_cast<ULONG_PTR>(name) >> 16) != 0)
        for(int i = 0; i < HCount; ++i)
            if(g_hooks[i].family != FamKernel && std::strcmp(g_hooks[i].name, name) == 0)
            {
                if(void* h = Claim(i, (void*)p))
                    return (FARPROC)h;
                if(g_orig[i].load() == (void*)p)
                    return (FARPROC)g_hooks[i].hook;
                break;
            }
    return p;
}

} // namespace

/* Games Philips lit only through Gaming FXGen: they have no amBX code and never
 * look for FXGen, so the screen light is on from the start (nothing of theirs
 * to follow). Matched on the exe name, case ignored. */
bool IsFxGenOnlyGame()
{
    char path[MAX_PATH]{};
    if(!GetModuleFileNameA(nullptr, path, MAX_PATH))
        return false;
    const char* base = path;
    for(const char* p = path; *p; ++p)
        if(*p == '\\' || *p == '/')
            base = p + 1;
    char exe[MAX_PATH]{};
    for(int i = 0; base[i] && i < MAX_PATH - 1; ++i)
        exe[i] = (char)((base[i] >= 'A' && base[i] <= 'Z') ? base[i] + 32 : base[i]);
    static const char* const kExact[] = {
        "moha.exe",                                         /* Medal of Honor Airborne (Fx006) */
        "oblivion.exe",                                     /* Oblivion (Fx001) */
        "nfsc.exe",                                         /* NFS Carbon (Fx002) */
        "retail-stranglehold.exe",                         /* Stranglehold (Fx004) */
        "lostplanetdx9.exe", "lostplanetdx10.exe",          /* Lost Planet (Fx005) */
        "crysis.exe",                                       /* Crysis (Fx008) */
        "iw3sp.exe", "iw3mp.exe",                           /* CoD4 (Fx009) */
        "assassinscreed_dx9.exe", "assassinscreed_dx10.exe", /* Assassin's Creed (Fx032) */
        "r6vegas2_game.exe",                                /* Rainbow Six Vegas 2 (Fx034) */
        "dirt.exe",                                         /* DiRT */
    };
    for(const char* name : kExact)
        if(std::strcmp(exe, name) == 0)
            return true;
    /* Red Alert 3 runs Data\\ra3_1.NN.game */
    const std::size_t n = std::strlen(exe);
    return n > 9 && std::strncmp(exe, "ra3_", 4) == 0 && std::strcmp(exe + n - 5, ".game") == 0;
}

void Attach(HMODULE self)
{
    g_self = self;
    char v[8]{};
    const DWORD n = GW_DEV_ENV("OPENRGB_AMBX_FXGEN", v, sizeof(v));
    g_enabled = !(n > 0 && n < sizeof(v) && v[0] == '0');
    if(n > 0 && n < sizeof(v) && v[0] == '1')
        g_active = true; /* forced on for this game */
    else if(g_enabled && IsFxGenOnlyGame())
        g_active = true; /* FXGen-only title: no amBX of its own */
    if(g_enabled)
        AmbxCube::g_grid_under = &GridUnder;
}

bool Enabled()
{
    return g_enabled;
}

void NoteAmbxOpened()
{
    if(g_ambx_opened.exchange(true))
        return;
    /* Turned on only for lack of amBX: the game's own lighting wins now. */
    if(g_auto_on.exchange(false))
    {
        g_active = false;
        GW_CAPTURE(LogApi("fxgen.off", "game opened amBX: following its own lighting"));
    }
}

void* ForImport(const char* dll, const char* fn, ULONG_PTR cur)
{
    if(!g_enabled || !dll)
        return nullptr;
    const unsigned fam = FamilyOf(dll);
    if(!fam)
        return nullptr;
    if(fn)
        return Claim(IndexOf(fn, fam), reinterpret_cast<void*>(cur));
    /* No name list: match the slot's address against the DLL's own exports. */
    HMODULE h = GetModuleHandleA(dll);
    if(!h)
        return nullptr;
    for(int i = 0; i < HCount; ++i)
        if((g_hooks[i].family & fam)
           && reinterpret_cast<ULONG_PTR>(GetProcAddress(h, g_hooks[i].name)) == cur)
            return Claim(i, reinterpret_cast<void*>(cur));
    return nullptr;
}

} // namespace AmbxFrameHook
