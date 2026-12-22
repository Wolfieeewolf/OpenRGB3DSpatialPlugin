// SPDX-License-Identifier: GPL-2.0-or-later
// Small helpers every kit uses around ambx_kit_api.h. Include once, in the kit's .cpp.
#ifndef OPENRGB_AMBX_KIT_H
#define OPENRGB_AMBX_KIT_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "ambx_kit_api.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace
{
const AmbxKitHost* g_host = nullptr;

/* What the hooks store (game threads), read each frame. Aligned dword stores are
 * atomic on x86; a value one frame old is fine. */
alignas(4) volatile std::uint32_t g_slot[32];

[[maybe_unused]] void Event(const char* ev, const char* detail = nullptr) { g_host->event(ev, detail); }
/* For the log of a dev copy (GW_DEV_LOG); nothing in the copy users get.
 *   char d[80]{};  KIT_DETAIL(d, "health %u", health);  Event("hit", d);
 *   Raw(d);        raw values, for working out thresholds */
#ifdef GW_DEV_LOG
#define KIT_DETAIL(d, ...) std::snprintf(d, sizeof(d), __VA_ARGS__)
#define KIT_LOG(tag, text) g_host->log(tag, text)
[[maybe_unused]] void Raw(const char* what) { g_host->note(what); }
#else
#define KIT_DETAIL(d, ...) ((void)0)
#define KIT_LOG(tag, text) ((void)0)
[[maybe_unused]] void Raw(const char*) {}
#endif
[[maybe_unused]] std::uint32_t Now() { return g_host->now(); }

/** Copy n bytes from a game pointer; false if it is not readable (any more). */
[[maybe_unused]] bool SafeRead(const void* p, void* out, std::size_t n) { return g_host->read(p, out, n) != 0; }

[[maybe_unused]] float SlotFloat(int i)
{
    const std::uint32_t u = g_slot[i];
    float f;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

/** Game-thread copy without memcpy (which may use SSE registers the game still
 *  holds values in). */
[[maybe_unused]] bool SafeCopyDwords(const void* p, volatile std::uint32_t* out, int n)
{
    __try
    {
        const volatile std::uint32_t* s = static_cast<const volatile std::uint32_t*>(p);
        for(int i = 0; i < n; ++i)
            out[i] = s[i];
        return true;
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

/** False when the wrapper is older or newer than this kit. */
[[maybe_unused]] bool HostOk(const AmbxKitHost* host)
{
    if(!host || host->api != AMBX_KIT_API)
        return false;
    g_host = host;
    return true;
}
} // namespace

#endif
