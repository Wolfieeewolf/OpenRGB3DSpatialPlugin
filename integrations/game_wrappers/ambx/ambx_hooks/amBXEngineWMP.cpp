// SPDX-License-Identifier: GPL-2.0-or-later
// Audio FXGen amBXEngineWMP.dll: forward Philips (see amBXEngineWMP.def) and
// intercept SendScriptForeground → AmbxPlayer → GW01 (real markup, not soft meter).
//
// WMP visualization imports GetInstance / SendScriptForeground / … from this DLL.
// Stock Philips builds the amBX scripts from audio; we tap the script text.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../../common/gw_capture_log.h"
#include "../../common/gw_udp_emit.h"
#include "../cube/ambx_engine.h"
#include "../player/ambx_player.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace
{

HMODULE g_self = nullptr;
HMODULE g_philips = nullptr;
AmbxEngine::Session g_session;

using FnSendScriptFg = void(__thiscall*)(void* self, const void* cxx_string);
FnSendScriptFg g_send_fg_tramp = nullptr;
alignas(16) unsigned char g_send_fg_tramp_bytes[32];
std::atomic<bool> g_hooked{false};

void Log(const char* api, const char* detail)
{
    GwCapture::LogApi(api, detail ? detail : "");
}

std::wstring PhilipsPath()
{
    wchar_t local[MAX_PATH]{};
    if(GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0)
        return {};
    return std::wstring(local) + L"\\OpenRGB\\ambx\\amBXEngineWMP.dll.philips.dll";
}

std::wstring PhilipsBesideSelf()
{
    wchar_t path[MAX_PATH]{};
    if(!g_self || !GetModuleFileNameW(g_self, path, MAX_PATH))
        return {};
    std::wstring p = path;
    const auto slash = p.find_last_of(L"\\/");
    if(slash == std::wstring::npos)
        return {};
    return p.substr(0, slash + 1) + L"amBXEngineWMP.philips.dll";
}

bool EnsurePhilips()
{
    if(g_philips)
        return true;
    const std::wstring beside = PhilipsBesideSelf();
    if(!beside.empty())
        g_philips = LoadLibraryW(beside.c_str());
    if(!g_philips)
    {
        const std::wstring aside = PhilipsPath();
        if(!aside.empty())
            g_philips = LoadLibraryW(aside.c_str());
    }
    if(!g_philips)
    {
        Log("amBXEngineWMP", "philips LoadLibrary failed");
        return false;
    }
    Log("amBXEngineWMP", "philips loaded");
    return true;
}

/** MSVC 8 / 9 std::basic_string<char> (Audio FXGen links MSVCP80). */
const char* Msvc80StringCStr(const void* s)
{
    if(!s || IsBadReadPtr(s, 24))
        return nullptr;
    struct Str
    {
        union
        {
            char* ptr;
            char buf[16];
        } bx;
        std::size_t size;
        std::size_t res;
    };
    const auto* st = (const Str*)s;
    if(st->size == 0 || st->size > 512u * 1024u)
        return nullptr;
    const char* p = (st->res < 16) ? st->bx.buf : st->bx.ptr;
    if(!p || IsBadReadPtr(p, st->size))
        return nullptr;
    return p;
}

void SubmitScriptText(const char* text, std::size_t n)
{
    if(!text || n < 8)
        return;
    if(!AmbxPlayer::LooksLikeMarkup((const unsigned char*)text, n)
       && text[0] != '<')
        return;
    const AmbxPlayer::SubmitResult r = g_session.Submit(text, n);
    char d[160];
    std::snprintf(d,
                  sizeof(d),
                  "ok=%d objs=%d n=%u head=%.40s",
                  r.ok ? 1 : 0,
                  r.objects,
                  (unsigned)n,
                  text);
    Log("WMP.SendScript", d);
}

bool InstallJmpHook(void* target, void* detour, void* trampoline, unsigned steal)
{
    if(!target || !detour || !trampoline || steal < 5 || steal > 16)
        return false;
    auto* src = (unsigned char*)target;
    auto* tr = (unsigned char*)trampoline;
    if(src[0] == 0xE9)
        return true;
    std::memcpy(tr, src, steal);
    tr[steal] = 0xE9;
    const auto back = (std::intptr_t)(src + steal) - (std::intptr_t)(tr + steal + 5);
    std::memcpy(tr + steal + 1, &back, 4);
    DWORD old = 0;
    if(!VirtualProtect(src, steal, PAGE_EXECUTE_READWRITE, &old))
        return false;
    src[0] = 0xE9;
    const auto rel = (std::intptr_t)detour - (std::intptr_t)(src + 5);
    std::memcpy(src + 1, &rel, 4);
    for(unsigned i = 5; i < steal; ++i)
        src[i] = 0x90;
    VirtualProtect(src, steal, old, &old);
    FlushInstructionCache(GetCurrentProcess(), src, steal);
    FlushInstructionCache(GetCurrentProcess(), tr, steal + 5);
    return true;
}

void __fastcall Hook_SendScriptForeground(void* self, void* /*edx*/, const void* cxx_string)
{
    if(const char* p = Msvc80StringCStr(cxx_string))
    {
        const std::size_t n = strnlen(p, 256u * 1024u);
        SubmitScriptText(p, n);
    }
    if(g_send_fg_tramp)
        g_send_fg_tramp(self, cxx_string);
}

bool TryHookSendScriptForeground()
{
    if(g_hooked.load())
        return true;
    if(!EnsurePhilips())
        return false;
    void* p = (void*)GetProcAddress(
        g_philips, "?SendScriptForeground@CamBXEngineWMP@@QAEXABV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@@Z");
    if(!p)
    {
        Log("amBXEngineWMP", "SendScriptForeground export missing");
        return false;
    }
    auto* src = (unsigned char*)p;
    /* mov eax,[esp+4]; mov edx,[ecx+154h] — 10 bytes */
    if(!(src[0] == 0x8B && src[1] == 0x44 && src[2] == 0x24 && src[3] == 0x04 && src[4] == 0x8B
         && src[5] == 0x91))
    {
        char d[64];
        std::snprintf(d, sizeof(d), "bad prologue %02X %02X %02X", src[0], src[1], src[2]);
        Log("amBXEngineWMP", d);
        return false;
    }
    constexpr unsigned kSteal = 10;
    if(!InstallJmpHook(p, (void*)&Hook_SendScriptForeground, g_send_fg_tramp_bytes, kSteal))
    {
        Log("amBXEngineWMP", "hook VirtualProtect failed");
        return false;
    }
    g_send_fg_tramp = (FnSendScriptFg)(void*)g_send_fg_tramp_bytes;
    g_hooked = true;
    char d[80];
    std::snprintf(d, sizeof(d), "SendScriptForeground hooked @%p", p);
    Log("amBXEngineWMP", d);
    return true;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID)
{
    if(reason == DLL_PROCESS_ATTACH)
    {
        g_self = mod;
        DisableThreadLibraryCalls(mod);
        GwCapture::BeginSession();
        Log("DllMain", "ATTACH amBXEngineWMP forward+hook");
        EnsurePhilips();
        TryHookSendScriptForeground();
        g_session.Start();
    }
    else if(reason == DLL_PROCESS_DETACH)
    {
        g_session.Stop();
        g_session.Clear();
        GwUdp::PushEndSession("amBXEngineWMP");
        GwCapture::EndSession();
        if(g_philips)
        {
            FreeLibrary(g_philips);
            g_philips = nullptr;
        }
    }
    return TRUE;
}
