// SPDX-License-Identifier: GPL-2.0-or-later

#include "ambx_jpak.h"

#include <cstdio>
#include <cstring>
#include <fstream>

namespace AmbxJpak
{
namespace
{

constexpr std::uint32_t kMagic = 0x4B41504Au; /* 'JPAK' LE */
constexpr std::uint32_t kHdrSize = 64;
constexpr std::uint32_t kEntStride = 32;

} // namespace

std::string Lower(std::string s)
{
    for(char& c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

bool Parse(const void* data, std::size_t len, std::vector<Entry>& out, std::string* error)
{
    out.clear();
    if(!data || len < kHdrSize)
    {
        if(error)
            *error = "too small";
        return false;
    }
    const auto* p = (const std::uint8_t*)data;
    auto u32 = [&](std::size_t off) -> std::uint32_t {
        return (std::uint32_t)p[off] | ((std::uint32_t)p[off + 1] << 8) | ((std::uint32_t)p[off + 2] << 16)
               | ((std::uint32_t)p[off + 3] << 24);
    };
    if(u32(0) != kMagic)
    {
        if(error)
            *error = "bad magic";
        return false;
    }
    const std::uint32_t count = u32(8);
    const std::uint32_t hdr = u32(12);
    if(hdr != kHdrSize || count == 0 || count > 4096)
    {
        if(error)
            *error = "bad header";
        return false;
    }
    /* Directory starts immediately after the 0x20-byte fixed prefix inside the 64-byte header
     * (first entry at file offset 0x20). Name strings live later (often @0xE00). */
    const std::size_t dir_begin = 0x20;
    if(dir_begin + (std::size_t)count * kEntStride > len)
    {
        if(error)
            *error = "truncated directory";
        return false;
    }
    out.reserve(count);
    for(std::uint32_t i = 0; i < count; ++i)
    {
        const std::size_t o = dir_begin + (std::size_t)i * kEntStride;
        const std::uint32_t name_off = u32(o + 0);
        const std::uint32_t size = u32(o + 4);
        const std::uint32_t data_off = u32(o + 8);
        if(size == 0 || data_off == 0 || data_off >= len || size > len - data_off)
            continue;
        if(name_off == 0 || name_off >= len)
            continue;
        std::size_t end = name_off;
        while(end < len && p[end] != 0 && (end - name_off) < 96)
            ++end;
        if(end <= name_off)
            continue;
        Entry e;
        e.name.assign((const char*)p + name_off, end - name_off);
        e.offset = data_off;
        e.size = size;
        out.push_back(std::move(e));
    }
    if(out.empty())
    {
        if(error)
            *error = "no entries";
        return false;
    }
    return true;
}

bool LoadFile(const char* path, std::vector<std::uint8_t>& file, std::vector<Entry>& entries, std::string* error)
{
    file.clear();
    entries.clear();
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
            *error = "cannot open";
        return false;
    }
    file.assign(std::istreambuf_iterator<char>(in), {});
    return Parse(file.data(), file.size(), entries, error);
}

bool FindAmbx(const std::vector<Entry>& entries, const std::vector<std::uint8_t>& file, const char* key,
              std::string& out_markup, std::string* matched_name)
{
    out_markup.clear();
    if(matched_name)
        matched_name->clear();
    if(!key || !key[0] || entries.empty() || file.empty())
        return false;

    std::string want = Lower(key);
    while(!want.empty() && (want.back() == ' ' || want.back() == '\r' || want.back() == '\n'))
        want.pop_back();
    /* strip directory junk if a bare path sneaks in */
    const std::size_t slash = want.find_last_of("\\/");
    if(slash != std::string::npos)
        want = want.substr(slash + 1);

    std::string base = want;
    const std::size_t dot = base.find_last_of('.');
    if(dot != std::string::npos)
    {
        const std::string ext = base.substr(dot);
        if(ext == ".ambx" || ext == ".retr" || ext == ".ini")
            base = base.substr(0, dot);
    }

    const Entry* ambx = nullptr;
    const Entry* retr = nullptr;
    const Entry* exact = nullptr;
    for(const Entry& e : entries)
    {
        const std::string n = Lower(e.name);
        if(n == want)
            exact = &e;
        std::string eb = n;
        const std::size_t d = eb.find_last_of('.');
        std::string ext;
        if(d != std::string::npos)
        {
            ext = eb.substr(d);
            eb = eb.substr(0, d);
        }
        if(eb != base)
            continue;
        if(ext == ".ambx")
            ambx = &e;
        else if(ext == ".retr")
            retr = &e;
    }
    const Entry* pick = exact ? exact : (ambx ? ambx : retr);
    /* Prefer .ambx even if exact matched a .retr name somehow */
    if(exact)
    {
        const std::string n = Lower(exact->name);
        if(n.size() >= 5 && n.compare(n.size() - 5, 5, ".retr") == 0 && ambx)
            pick = ambx;
    }
    if(!pick || pick->size < 8 || pick->offset + pick->size > file.size())
        return false;
    /* Only feed experience markup — skip scripts.ini and empty retracts if tiny */
    if(pick->size >= 5)
    {
        const char* h = (const char*)file.data() + pick->offset;
        if(!(h[0] == '<' && (h[1] == 'a' || h[1] == 'A')))
            return false;
    }
    out_markup.assign((const char*)file.data() + pick->offset, pick->size);
    if(matched_name)
        *matched_name = pick->name;
    return true;
}

} // namespace AmbxJpak
