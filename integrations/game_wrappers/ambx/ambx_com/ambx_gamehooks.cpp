// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Game kits: what the wrapper knows about one particular game (kits/ambx_kit_api.h).
 *
 * The wrapper itself is the same file for every game and only knows how events feel
 * (ambx_feel.h). A folder "ambx_kit" beside it can add a kit: a small DLL that finds the
 * game's values and says what happens, and a text file with that game's own effects.
 * Without a kit, or when the kit does not know this build of the game, everything
 * standard still works: the game's own amBX, light from the picture, controller rumble.
 *
 * The idea of hooking games that have no amBX comes from Philips' Gaming FXGen add-ons;
 * the code, the effects and everything a kit does with them are our own.
 *
 *  - Kits are looked for on the first frame the game shows (after any exe wrapper such as
 *    Steam's has finished), on the render thread.
 *  - A kit's hooks go in all together or not at all: one byte that differs and the game
 *    is left alone.
 *  - A stub runs the game's own instruction(s) first, then copies registers into the
 *    kit's variables, then jumps back: the game sees no difference.
 */
#include "ambx_gamehooks.h"

#include "ambx_feel.h"

#include <windows.h>

#include "../../common/gw_capture_log.h"
#include "../kits/ambx_kit_api.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace AmbxGameHooks
{
namespace
{
const AmbxKit* g_kit = nullptr;
std::string g_kit_name = "game"; /* for the log */
std::uint8_t* g_base = nullptr;  /* the game's exe */
std::wstring g_kit_dir;          /* set only by tests; else beside this DLL */
bool g_tried = false;

/** Copy from a game pointer; 0 if it is not readable (any more). */
int Read(const void* p, void* out, std::size_t n)
{
    __try
    {
        std::memcpy(out, p, n);
        return 1;
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

/* ================================================================ hooks */

#ifdef _M_IX86
void Put8(std::uint8_t*& p, std::uint8_t v) { *p++ = v; }
void Put32(std::uint8_t*& p, std::uint32_t v) { std::memcpy(p, &v, 4); p += 4; }

/* Builds one stub: original bytes, captures, jmp back. Returns bytes used. */
std::size_t BuildStub(std::uint8_t* stub, std::uint8_t* at, const AmbxSpot& s)
{
    std::uint8_t* p = stub;
    std::memcpy(p, s.sig, s.len);
    if(s.call_at >= 0)
    {
        /* rel32 is relative to the end of that instruction: re-aim it. */
        std::int32_t rel;
        std::memcpy(&rel, s.sig + s.call_at + 1, 4);
        const std::uintptr_t target = (std::uintptr_t)at + s.call_at + 5 + rel;
        const std::int32_t nrel = (std::int32_t)(target - ((std::uintptr_t)p + s.call_at + 5));
        std::memcpy(p + s.call_at + 1, &nrel, 4);
    }
    p += s.len;
    Put8(p, 0x9C); /* pushfd */
    Put8(p, 0xFC); /* cld, for our C callbacks (popfd puts it back) */
    for(const AmbxCapture& c : s.cap)
    {
        const std::uint32_t addr = (std::uint32_t)(std::uintptr_t)c.slot;
        switch(c.op)
        {
        case AmbxOp::Store: /* mov [addr], reg */
            Put8(p, 0x89);
            Put8(p, (std::uint8_t)(0x05 | (c.reg << 3)));
            Put32(p, addr);
            break;
        case AmbxOp::Zero: /* mov dword [addr], 0 */
            Put8(p, 0xC7);
            Put8(p, 0x05);
            Put32(p, addr);
            Put32(p, 0);
            break;
        case AmbxOp::Count: /* inc dword [addr] */
            Put8(p, 0xFF);
            Put8(p, 0x05);
            Put32(p, addr);
            break;
        case AmbxOp::StoreSt0: /* fst dword [addr] */
            Put8(p, 0xD9);
            Put8(p, 0x15);
            Put32(p, addr);
            break;
        case AmbxOp::StoreXmm: /* movss [addr], xmmN */
            Put8(p, 0xF3);
            Put8(p, 0x0F);
            Put8(p, 0x11);
            Put8(p, (std::uint8_t)(0x05 | (c.reg << 3)));
            Put32(p, addr);
            break;
        case AmbxOp::Call: /* pushad; push esp; call fn; add esp,4; popad */
            Put8(p, 0x60);
            Put8(p, 0x54);
            Put8(p, 0xE8);
            Put32(p, (std::uint32_t)((std::uintptr_t)c.fn - ((std::uintptr_t)p + 4)));
            Put8(p, 0x83);
            Put8(p, 0xC4);
            Put8(p, 0x04);
            Put8(p, 0x61);
            break;
        case AmbxOp::None:
            break;
        }
    }
    Put8(p, 0x9D); /* popfd */
    Put8(p, 0xE9); /* jmp back */
    Put32(p, (std::uint32_t)((std::uintptr_t)(at + s.len) - ((std::uintptr_t)p + 4)));
    return (std::size_t)(p - stub);
}

constexpr int kLongest = 12; /* bytes a spot may cover; the jump itself takes 5 */

/* -1 if every spot matches, else the first spot (0-based) that does not. */
int FirstMismatch(const AmbxSpot* spots, int count)
{
    for(int i = 0; i < count; ++i)
    {
        const AmbxSpot& s = spots[i];
        std::uint8_t cur[kLongest]{};
        if(s.len < 5 || s.len > kLongest || !Read(g_base + s.rva, cur, s.len) || std::memcmp(cur, s.sig, s.len) != 0)
            return i;
    }
    return -1;
}

/** Every spot, or none if any differs. */
int Hook(const AmbxSpot* spots, int count, const char* build)
{
    constexpr int kMost = 32; /* a stub is well under 128 bytes */
    const int differs = count > 0 && count <= kMost ? FirstMismatch(spots, count) : 0;
    if(differs >= 0)
    {
        GW_LOG_ALWAYS("gamehooks.skip", "%s: not build %s (spot %d differs), no hooks", g_kit_name.c_str(), build,
                      differs + 1);
        return 0;
    }
    std::uint8_t* stubs = static_cast<std::uint8_t*>(
        VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if(!stubs)
        return 0;
    std::uint8_t* next = stubs;
    for(int i = 0; i < count; ++i)
    {
        const AmbxSpot& s = spots[i];
        std::uint8_t* at = g_base + s.rva;
        std::uint8_t* stub = next;
        next += (BuildStub(stub, at, s) + 15) & ~std::size_t(15);

        DWORD old = 0;
        if(!VirtualProtect(at, s.len, PAGE_EXECUTE_READWRITE, &old))
            continue;
        std::uint8_t patch[kLongest];
        std::memset(patch, 0x90, sizeof(patch));
        patch[0] = 0xE9;
        const std::int32_t rel = (std::int32_t)((std::uintptr_t)stub - ((std::uintptr_t)at + 5));
        std::memcpy(patch + 1, &rel, 4);
        /* Tail first, the jmp's first bytes last, so a thread passing by
         * sees either the old instruction start or the whole jmp. */
        std::memcpy(at + 5, patch + 5, s.len - 5);
        std::memcpy(at + 1, patch + 1, 4);
        at[0] = 0xE9;
        VirtualProtect(at, s.len, old, &old);
    }
    FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
    DWORD old = 0;
    VirtualProtect(stubs, 4096, PAGE_EXECUTE_READ, &old);

    GW_LOG_ALWAYS("gamehooks.on", "%s: %d hooks in (build %s)", g_kit_name.c_str(), count, build);
    return 1;
}
#else
/* 64-bit games: kits can read values and call the game's exports, but not hook yet. */
int Hook(const AmbxSpot*, int, const char* build)
{
    GW_LOG_ALWAYS("gamehooks.skip", "%s: hooks are 32-bit only (build %s)", g_kit_name.c_str(), build);
    return 0;
}
#endif

/* ================================================================ what a kit can call */

uint32_t Now()
{
    return GetTickCount();
}

#ifdef GW_DEV_LOG
void Note(const char* tag, const char* what, const char* detail)
{
    GW_LOG_ALWAYS(tag, detail ? "%s %s (%s)" : "%s %s", g_kit_name.c_str(), what, detail);
}

#endif

/* The kit's own notes: nothing in the copy users get, but always safe to call. */
void KitLog([[maybe_unused]] const char* tag, [[maybe_unused]] const char* text)
{
    GW_CAPTURE(LogApiAlways(tag, text));
}

void KitEvent(const char* name, [[maybe_unused]] const char* detail)
{
#ifdef GW_DEV_LOG
    Note("game.event", name, detail);
#endif
    AmbxFeel::Trigger(name);
}

void KitNote([[maybe_unused]] const char* text)
{
#ifdef GW_DEV_LOG
    Note("game.raw", text, nullptr);
#endif
}

void KitHitShake(float strength, float angle, int began)
{
    AmbxFeel::HitShake(strength, angle, began != 0);
}

/* ================================================================ finding the kit */

void ExeName(char* out, std::size_t n)
{
    out[0] = 0;
    char path[MAX_PATH]{};
    if(!GetModuleFileNameA(nullptr, path, MAX_PATH))
        return;
    const char* base = path;
    for(const char* p = path; *p; ++p)
        if(*p == '\\' || *p == '/')
            base = p + 1;
    std::size_t i = 0;
    for(; base[i] && i + 1 < n; ++i)
        out[i] = (char)((base[i] >= 'A' && base[i] <= 'Z') ? base[i] + 32 : base[i]);
    out[i] = 0;
}

/** The folder with the kits: "ambx_kit" beside this DLL. */
std::wstring KitDir()
{
    if(!g_kit_dir.empty())
        return g_kit_dir;
    HMODULE self = nullptr;
    wchar_t path[MAX_PATH]{};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<const wchar_t*>(&KitDir), &self))
        return {};
    const DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    if(!n || n >= MAX_PATH)
        return {};
    std::wstring dir(path, n);
    return dir.substr(0, dir.find_last_of(L"\\/") + 1) + L"ambx_kit";
}

std::vector<std::wstring> Files(const std::wstring& dir, const wchar_t* ext)
{
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*" + ext).c_str(), &fd);
    if(h == INVALID_HANDLE_VALUE)
        return out;
    do
    {
        const std::wstring name = fd.cFileName;
        const std::size_t n = std::wcslen(ext);
        /* "*.dll" also finds "x.dll_old" through short names */
        if(!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && name.size() > n && _wcsicmp(name.c_str() + name.size() - n, ext) == 0)
            out.push_back(name.substr(0, name.size() - n));
    } while(FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

std::string Narrow(const std::wstring& w)
{
    char out[MAX_PATH * 3]{};
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out, sizeof(out), nullptr, nullptr);
    return out;
}

void LoadFxFile(const std::wstring& dir, const std::wstring& name)
{
    HANDLE h = CreateFileW((dir + L"\\" + name + L".fx").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if(h == INVALID_HANDLE_VALUE)
        return;
    LARGE_INTEGER size{};
    std::string text;
    DWORD got = 0;
    if(GetFileSizeEx(h, &size) && size.QuadPart < 1024 * 1024)
    {
        text.resize((std::size_t)size.QuadPart);
        if(!ReadFile(h, text.empty() ? nullptr : &text[0], (DWORD)text.size(), &got, nullptr))
            got = 0;
    }
    CloseHandle(h);
    text.resize(got);
    const std::string file = Narrow(name) + ".fx";
    [[maybe_unused]] const int bad = AmbxFeel::LoadFx(text.c_str(), file.c_str());
    GW_LOG_ALWAYS("kit.fx", "%s: effects loaded, %d line(s) skipped", file.c_str(), bad);
}

bool StartKit(const std::wstring& dir, const std::wstring& name, const char* exe)
{
    [[maybe_unused]] const std::string file = Narrow(name) + ".dll";
    HMODULE dll = LoadLibraryExW((dir + L"\\" + name + L".dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    const auto start = dll ? reinterpret_cast<AmbxKitStartFn>(GetProcAddress(dll, "AmbxKitStart")) : nullptr;
    if(!start)
    {
        GW_LOG_ALWAYS("kit.skip", "%s: %s", file.c_str(),
                      dll ? "not a kit" : GetLastError() == ERROR_BAD_EXE_FORMAT ? "wrong kind (32 / 64-bit)" : "does not load");
        if(dll)
            FreeLibrary(dll);
        return false;
    }
    static char s_exe[MAX_PATH];
    std::snprintf(s_exe, sizeof(s_exe), "%s", exe);
    static AmbxKitHost s_offer;
    s_offer = AmbxKitHost{AMBX_KIT_API, g_base, s_exe, &Now, &Read, &Hook, &KitEvent, &KitNote, &KitLog,
                         &AmbxFeel::WindFrom, &AmbxFeel::Shake, &KitHitShake, &AmbxFeel::HitRange, &AmbxFeel::SceneAt};
    g_kit_name = Narrow(name);
    const AmbxKit* kit = start(&s_offer);
    if(!kit || kit->api != AMBX_KIT_API || !kit->tick)
    {
        GW_LOG_ALWAYS("kit.skip", "%s: does not know this build of %s, standard effects only", file.c_str(), exe);
        g_kit_name = "game";
        return false; /* stays loaded: harmless, and safe if it did start a thread */
    }
    g_kit_name = kit->name;
    LoadFxFile(dir, name);
    GW_LOG_ALWAYS("kit.on", "%s for %s (build %s)", file.c_str(), exe, kit->build ? kit->build : "?");
    g_kit = kit;
    return true;
}

void FindKit()
{
    const std::wstring dir = KitDir();
    if(dir.empty() || GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES)
        return;
    GW_CAPTURE(BeginSession());
    if(!g_base)
        g_base = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr));
    char exe[MAX_PATH];
    ExeName(exe, sizeof(exe));
    for(const std::wstring& name : Files(dir, L".dll"))
        if(StartKit(dir, name, exe))
            return;
    /* Effects without a kit DLL: someone's own taste over the standard ones. */
    if(Files(dir, L".dll").empty())
        for(const std::wstring& name : Files(dir, L".fx"))
            LoadFxFile(dir, name);
}

} // namespace

void Picture(float brightness)
{
    if(g_kit && g_kit->picture)
        g_kit->picture(brightness, GetTickCount());
}

void OnFrame()
{
    AmbxFeel::Frame(GetTickCount(), g_kit_name.c_str()); /* first: cutscenes may have no player */
    if(!g_tried)
    {
        g_tried = true;
        FindKit();
    }
    if(g_kit)
        g_kit->tick(GetTickCount());
}

void PadRumble(unsigned pad, std::uint16_t left, std::uint16_t right)
{
    AmbxFeel::PadRumble(pad, left, right);
}

bool Mix(std::uint32_t now, std::uint32_t* grid27, float* fan9, float* rumble9, float* speed9, std::uint8_t* wave9)
{
    return AmbxFeel::Mix(now, grid27, fan9, rumble9, speed9, wave9);
}

#ifdef AMBX_KIT_TEST
/* Tests only: a made-up game image and where its kits are. */
void TestGame(void* image, const wchar_t* kits)
{
    g_base = static_cast<std::uint8_t*>(image);
    g_kit_dir = kits;
}
bool TestKitOn()
{
    return g_kit != nullptr;
}
#endif

} // namespace AmbxGameHooks
