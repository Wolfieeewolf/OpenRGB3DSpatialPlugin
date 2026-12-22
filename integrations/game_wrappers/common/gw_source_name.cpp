// SPDX-License-Identifier: GPL-2.0-or-later

#include "gw_source_name.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace GwSource
{

namespace
{

std::uint32_t Fnv1a32(const char* s)
{
    std::uint32_t h = 2166136261u;
    for(; s && *s; ++s)
    {
        h ^= static_cast<unsigned char>(*s);
        h *= 16777619u;
    }
    return h;
}

} // namespace

void FromHostExe(char out[kSourceBytes], const char* prefix)
{
    std::memset(out, 0, kSourceBytes);
    if(!prefix)
        prefix = "";
    const std::size_t pre_len = std::strlen(prefix);
    if(pre_len >= kSourceBytes)
    {
        std::memcpy(out, prefix, kSourceBytes - 1);
        return;
    }
    std::memcpy(out, prefix, pre_len);

#ifdef _WIN32
    wchar_t path_w[MAX_PATH]{};
    if(GetModuleFileNameW(nullptr, path_w, MAX_PATH) == 0)
        return;
    const wchar_t* base = path_w;
    for(const wchar_t* p = path_w; *p; ++p)
    {
        if(*p == L'\\' || *p == L'/')
            base = p + 1;
    }
    char utf8[MAX_PATH]{};
    if(WideCharToMultiByte(CP_UTF8, 0, base, -1, utf8, (int)sizeof(utf8), nullptr, nullptr) <= 0)
        return;

    const std::size_t room = (kSourceBytes - 1) - pre_len;
    const std::size_t name_len = std::strlen(utf8);
    if(name_len <= room)
    {
        std::memcpy(out + pre_len, utf8, name_len);
        return;
    }

    /* Keep a readable stem + 4-hex FNV of the full basename. */
    char hex[8];
    std::snprintf(hex, sizeof(hex), "%04x", static_cast<unsigned>(Fnv1a32(utf8) & 0xFFFFu));
    const std::size_t hex_len = 4;
    const std::size_t stem = (room > hex_len + 1) ? (room - hex_len - 1) : 0;
    if(stem > 0)
        std::memcpy(out + pre_len, utf8, stem);
    out[pre_len + stem] = '#';
    std::memcpy(out + pre_len + stem + 1, hex, hex_len);
#else
    (void)pre_len;
#endif
}

} // namespace GwSource
