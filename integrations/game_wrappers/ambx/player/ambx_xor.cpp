// SPDX-License-Identifier: GPL-2.0-or-later

#include "ambx_xor.h"

#include "ambx_player.h"

#include <cstdint>
#include <cstring>

namespace AmbxXor
{
namespace
{

constexpr char kKey[] = "amBX";
constexpr std::size_t kKeyLen = 4;

void XorInto(const std::uint8_t* in, std::size_t n, std::string& out)
{
    out.resize(n);
    for(std::size_t i = 0; i < n; ++i)
        out[i] = (char)(in[i] ^ (std::uint8_t)kKey[i % kKeyLen]);
}

} // namespace

bool LooksLikeViewerScript(const void* data, std::size_t len)
{
    if(!data || len < 16)
        return false;
    const auto* p = (const std::uint8_t*)data;
    if(AmbxPlayer::LooksLikeMarkup(p, len))
        return false;
    if(p[0] == 0x04 && p[1] == 0x03 && p[2] == 0x02 && p[3] == 0x01)
        return false;
    char head[8];
    for(int i = 0; i < 8; ++i)
        head[i] = (char)(p[i] ^ (std::uint8_t)kKey[i % kKeyLen]);
    return head[0] == '<' && head[1] == 'a' && head[2] == 'm'
           && (head[3] == 'B' || head[3] == 'b') && (head[4] == 'X' || head[4] == 'x');
}

bool DecodeToMarkup(const void* data, std::size_t len, std::string& out)
{
    out.clear();
    if(!data || len < 8)
        return false;
    XorInto((const std::uint8_t*)data, len, out);
    if(!AmbxPlayer::LooksLikeMarkup(out.data(), out.size()))
    {
        out.clear();
        return false;
    }
    return true;
}

} // namespace AmbxXor
