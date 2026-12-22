// SPDX-License-Identifier: GPL-2.0-or-later

#include "ambx_hh.h"

#include "ambx_player.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace AmbxHh
{
namespace
{

/* Historical Steam build .data RVA/file offset for the 274-u32 table. Verified by
 * scanning for a plausible u32 array when the fixed offset fails. */
constexpr std::uint32_t kHistoricalFileOff = 0x1660CF8u;

std::string MakeAlphabet()
{
    std::string a;
    a.push_back('\t');
    for(int c = 0x20; c <= 0x7D; ++c)
        a.push_back((char)c);
    return a;
}

int AlphaIndex(const std::string& alpha, unsigned char c)
{
    for(std::size_t i = 0; i < alpha.size(); ++i)
        if((unsigned char)alpha[i] == c)
            return (int)i;
    return -1;
}

bool LooksLikePlainMarkup(const void* data, std::size_t len)
{
    return AmbxPlayer::LooksLikeMarkup(data, len);
}

bool ReadFileAll(const char* path, std::vector<std::uint8_t>& out)
{
    std::ifstream in(path, std::ios::binary);
    if(!in)
        return false;
    out.assign(std::istreambuf_iterator<char>(in), {});
    return !out.empty();
}

bool TableLooksPlausible(const std::uint32_t* t)
{
    /* Keystream entries for HH are small residues (typically < 95).
     * Avoid the identifier `small` — Windows rpcndr.h macros it. */
    int n_small = 0;
    for(std::size_t i = 0; i < kTableLen; ++i)
    {
        if(t[i] < 95)
            ++n_small;
        if(t[i] > 1000000)
            return false;
    }
    return n_small > 200;
}

bool ExtractTable(const std::vector<std::uint8_t>& file, std::vector<std::uint32_t>& table)
{
    table.assign(kTableLen, 0);
    auto try_at = [&](std::size_t off) -> bool {
        if(off + kTableLen * 4 > file.size())
            return false;
        for(std::size_t i = 0; i < kTableLen; ++i)
        {
            const std::size_t o = off + i * 4;
            table[i] = (std::uint32_t)file[o] | ((std::uint32_t)file[o + 1] << 8)
                       | ((std::uint32_t)file[o + 2] << 16) | ((std::uint32_t)file[o + 3] << 24);
        }
        return TableLooksPlausible(table.data());
    };

    if(try_at(kHistoricalFileOff))
        return true;

    /* Slow scan: look for 274 consecutive small u32s. */
    const std::size_t limit = file.size() > 16 * 1024 * 1024 ? file.size() - kTableLen * 4 : 0;
    for(std::size_t off = 0; off + kTableLen * 4 <= file.size(); off += 4)
    {
        if(off > limit && limit != 0)
            break;
        if(try_at(off))
            return true;
        if(off > 64 * 1024 * 1024)
            break;
    }
    return false;
}

#ifdef _WIN32
void ProbeSteamCommon(std::vector<std::string>& paths)
{
    const char* env = getenv("OPENRGB_AMBX_BIAHH");
    if(env && env[0])
        paths.push_back(env);

    auto add_game = [&](const std::string& root) {
        /* Steam layout variants: with/without apostrophe; exe at root or Binaries\. */
        const char* titles[] = {
            "Brothers in Arms Hell's Highway",
            "Brothers in Arms Hells Highway",
        };
        for(const char* title : titles)
        {
            const std::string base = root + title;
            paths.push_back(base + "\\biahh.exe");
            paths.push_back(base + "\\Binaries\\biahh.exe");
        }
    };

    char prog[MAX_PATH]{};
    if(GetEnvironmentVariableA("ProgramFiles(x86)", prog, MAX_PATH))
        add_game(std::string(prog) + "\\Steam\\steamapps\\common\\");

    const char* drives[] = {"D:\\", "E:\\", "F:\\", "G:\\"};
    for(const char* d : drives)
    {
        add_game(std::string(d) + "SteamLibrary\\steamapps\\common\\");
        add_game(std::string(d) + "Steam\\steamapps\\common\\");
        add_game(std::string(d) + "Games\\");
    }
}
#endif

} // namespace

bool LooksScrambled(const void* data, std::size_t len)
{
    if(!data || len < 16)
        return false;
    if(LooksLikePlainMarkup(data, len))
        return false;
    const auto* p = (const unsigned char*)data;
    if(p[0] == 0x04 && p[1] == 0x03 && p[2] == 0x02 && p[3] == 0x01)
        return false; /* bn */
    /* Scrambled HH files are mostly alphabet bytes, rarely start with '<'. */
    int alphaish = 0;
    const std::size_t n = len < 256 ? len : 256;
    for(std::size_t i = 0; i < n; ++i)
    {
        const unsigned char c = p[i];
        if(c == '\t' || (c >= 0x20 && c <= 0x7D))
            ++alphaish;
    }
    return alphaish > (int)(n * 3 / 4) && p[0] != '<';
}

bool LoadKeytableFromExe(const char* exe_path, std::vector<std::uint32_t>& table, std::string* error)
{
    std::vector<std::uint8_t> file;
    if(!ReadFileAll(exe_path, file))
    {
        if(error)
            *error = "cannot read biahh.exe";
        return false;
    }
    if(!ExtractTable(file, table))
    {
        if(error)
            *error = "keytable not found in exe";
        return false;
    }
    return true;
}

bool FindBiahhExe(std::string& out_path)
{
    out_path.clear();
#ifdef _WIN32
    std::vector<std::string> paths;
    ProbeSteamCommon(paths);
    for(const std::string& p : paths)
    {
        if(GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            out_path = p;
            return true;
        }
    }
#endif
    return false;
}

bool Decode(const void* data, std::size_t len, const std::vector<std::uint32_t>& table, std::string& out)
{
    out.clear();
    if(!data || !len || table.size() < kTableLen)
        return false;
    const std::string alpha = MakeAlphabet();
    const auto* p = (const unsigned char*)data;
    out.resize(len);
    for(std::size_t n = 0; n < len; ++n)
    {
        const unsigned char c = p[n];
        const int idx = AlphaIndex(alpha, c);
        if(idx < 0)
        {
            out[n] = (char)c; /* keep as-is (should be rare) */
            continue;
        }
        const std::uint32_t t = table[n % kTableLen];
        const int plain_i = (int)(((std::int64_t)idx - (std::int64_t)(t % 95) + 95 * 16) % 95);
        out[n] = alpha[(std::size_t)plain_i];
    }
    return LooksLikePlainMarkup(out.data(), out.size());
}

bool TryDecodeToMarkup(const void* data, std::size_t len, std::string& out, std::string* error)
{
    out.clear();
    if(!LooksScrambled(data, len))
        return false;
    static std::vector<std::uint32_t> s_table;
    static bool s_tried = false;
    static bool s_ok = false;
    if(!s_tried)
    {
        s_tried = true;
        std::string path;
        if(FindBiahhExe(path))
            s_ok = LoadKeytableFromExe(path.c_str(), s_table, error);
        else if(error)
            *error = "biahh.exe not found (set OPENRGB_AMBX_BIAHH)";
    }
    if(!s_ok)
        return false;
    return Decode(data, len, s_table, out);
}

} // namespace AmbxHh
