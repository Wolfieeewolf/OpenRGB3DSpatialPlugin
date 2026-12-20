// SPDX-License-Identifier: GPL-2.0-or-later

#include "ambx_bn.h"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>

namespace AmbxBn
{
namespace
{

/* Period-7 XOR key recovered from Effect Editor library cribs (ASCII "ambxsdk"). */
constexpr char kKey[] = "ambxsdk";
constexpr std::size_t kKeyLen = 7;
constexpr std::size_t kHeaderSize = 32;

void XorKeystream(const std::uint8_t* in, std::size_t n, std::string& out)
{
    out.resize(n);
    for(std::size_t i = 0; i < n; ++i)
        out[i] = (char)(in[i] ^ (std::uint8_t)kKey[i % kKeyLen]);
}

bool LooksLikeMarkupChunk(const std::string& s)
{
    return s.find("<amBX>") != std::string::npos || s.find("<ambx>") != std::string::npos
           || s.find("<media>") != std::string::npos || s.find("<experience>") != std::string::npos;
}

std::uint32_t ReadU32(const std::uint8_t* p)
{
    return (std::uint32_t)p[0] | ((std::uint32_t)p[1] << 8) | ((std::uint32_t)p[2] << 16)
           | ((std::uint32_t)p[3] << 24);
}

} // namespace

bool LooksLikeBn(const void* data, std::size_t len)
{
    if(!data || len < kHeaderSize + 8)
        return false;
    const auto* p = (const std::uint8_t*)data;
    return p[0] == 0x04 && p[1] == 0x03 && p[2] == 0x02 && p[3] == 0x01;
}

bool DecodeToMarkup(const void* data, std::size_t len, std::string& out, std::string* error)
{
    out.clear();
    if(!LooksLikeBn(data, len))
    {
        if(error)
            *error = "not an amBX_bn container";
        return false;
    }
    const auto* p = (const std::uint8_t*)data;
    const std::uint32_t script_len = ReadU32(p + 28);
    if(script_len < 8 || kHeaderSize + script_len > len)
    {
        if(error)
            *error = "amBX_bn script length out of range";
        return false;
    }

    std::string chunk;
    XorKeystream(p + kHeaderSize, script_len, chunk);
    if(LooksLikeMarkupChunk(chunk))
        out += chunk;

    std::size_t pos = kHeaderSize + script_len;
    int chunks = 0;
    while(pos + 8 <= len && chunks < 64)
    {
        const std::uint32_t n = ReadU32(p + pos);
        if(n < 8 || pos + 4 + n > len)
            break;
        XorKeystream(p + pos + 4, n, chunk);
        if(!LooksLikeMarkupChunk(chunk))
            break;
        out += chunk;
        pos += 4 + n;
        ++chunks;
    }

    /* Optional raw tail: some library files keep another XOR markup blob without a
     * length prefix. Most SDK .amBX_bn files instead end in a ~0.5–1.2KB binary
     * trailer (BE u32 type=2 + effect name + keyframe payload) — not markup. */
    if(pos + 16 <= len)
    {
        const std::uint32_t be_type = ((std::uint32_t)p[pos] << 24) | ((std::uint32_t)p[pos + 1] << 16)
                                      | ((std::uint32_t)p[pos + 2] << 8) | (std::uint32_t)p[pos + 3];
        if(be_type != 2)
        {
            XorKeystream(p + pos, len - pos, chunk);
            if(LooksLikeMarkupChunk(chunk))
                out += chunk;
        }
        /* type=2: metadata only — InspectType2Trailer; never treat as markup. */
    }

    if(out.empty())
    {
        if(error)
            *error = "amBX_bn decoded empty markup";
        return false;
    }
    return true;
}

Type2Info InspectType2Trailer(const void* data, std::size_t len)
{
    Type2Info info;
    if(!LooksLikeBn(data, len))
        return info;
    const auto* p = (const std::uint8_t*)data;
    const std::uint32_t script_len = ReadU32(p + 28);
    if(script_len < 8 || kHeaderSize + script_len > len)
        return info;

    std::size_t pos = kHeaderSize + script_len;
    int chunks = 0;
    while(pos + 8 <= len && chunks < 64)
    {
        const std::uint32_t n = ReadU32(p + pos);
        if(n < 8 || pos + 4 + n > len)
            break;
        std::string chunk;
        XorKeystream(p + pos + 4, n, chunk);
        if(!LooksLikeMarkupChunk(chunk))
            break;
        pos += 4 + n;
        ++chunks;
    }
    if(pos + 20 > len)
        return info;
    const std::uint32_t be_type = ((std::uint32_t)p[pos] << 24) | ((std::uint32_t)p[pos + 1] << 16)
                                  | ((std::uint32_t)p[pos + 2] << 8) | (std::uint32_t)p[pos + 3];
    if(be_type != 2)
        return info;
    info.present = true;
    info.offset = pos;
    info.size = len - pos;
    /* Layout: BE type=2 | u32 | u32=4 | u32=1 | u32=1 | u8 namelen | name… | payload */
    constexpr std::size_t kNameOff = 20;
    if(pos + kNameOff < len)
    {
        const std::uint8_t namelen = p[pos + kNameOff];
        if(namelen >= 4 && namelen <= 96 && pos + kNameOff + 1 + namelen <= len)
        {
            bool ok = true;
            for(std::uint8_t i = 0; i < namelen; ++i)
            {
                const std::uint8_t c = p[pos + kNameOff + 1 + i];
                if(c < 32 || c >= 127)
                {
                    ok = false;
                    break;
                }
            }
            if(ok)
                info.effect_name.assign((const char*)p + pos + kNameOff + 1, namelen);
        }
    }
    return info;
}

bool DecodeFile(const char* path, std::string& out, std::string* error)
{
    out.clear();
    if(!path || !path[0])
    {
        if(error)
            *error = "empty path";
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    if(!in)
    {
        if(error)
            *error = "failed to open file";
        return false;
    }
    std::vector<char> buf((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return DecodeToMarkup(buf.data(), buf.size(), out, error);
}

} // namespace AmbxBn
