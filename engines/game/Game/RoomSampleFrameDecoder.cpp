// SPDX-License-Identifier: GPL-2.0-or-later

#include "RoomSampleFrameDecoder.h"
#include "RoomSampleFrameProtocol.h"
#include "GameTelemetryBridge.h"
#include "PluginLog.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

static unsigned long long NowMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

static std::uint32_t ReadU32(const unsigned char* p)
{
    return (std::uint32_t)p[0] | ((std::uint32_t)p[1] << 8) | ((std::uint32_t)p[2] << 16) | ((std::uint32_t)p[3] << 24);
}

/* Header and sparse LED texels -> (flat, rgba) pairs sorted by flat (for lookups). */
static bool Decode(const unsigned char* data,
            std::size_t size,
            RoomSampleFrameProtocol::FrameHeader& hdr,
            std::vector<std::uint32_t>& flats,
            std::vector<unsigned char>& rgba)
{
    if(data == nullptr || size < RoomSampleFrameProtocol::kFrameHeaderBytes)
    {
        return false;
    }
    std::memcpy(&hdr, data, sizeof(hdr));
    if(hdr.magic != RoomSampleFrameProtocol::kFrameMagic || hdr.version != RoomSampleFrameProtocol::kVersion ||
       hdr.header_bytes != RoomSampleFrameProtocol::kFrameHeaderBytes)
    {
        return false;
    }
    std::size_t raw_bytes = 0;
    if(!RoomSampleFrameProtocol::TryComputeRgbaBytes(hdr.size_x, hdr.size_y, hdr.size_z, raw_bytes) ||
       raw_bytes != hdr.rgba_raw_size || raw_bytes == 0)
    {
        return false;
    }
    /* Sparse LED payload only (the mod's format). */
    if((hdr.flags & RoomSampleFrameProtocol::kFlagSparseLedTexels) == 0 || hdr.rgba_stored_size < 4u ||
       (std::size_t)hdr.header_bytes + hdr.rgba_stored_size > size)
    {
        return false;
    }
    const unsigned char* payload = data + hdr.header_bytes;
    const std::uint32_t count = ReadU32(payload);
    if(count > RoomSampleFrameProtocol::kMaxImportantCells ||
       RoomSampleFrameProtocol::SparseLedPayloadBytes(count) != hdr.rgba_stored_size)
    {
        return false;
    }
    const unsigned char* p = payload + 4;
    flats.clear();
    rgba.clear();
    flats.reserve(count);
    rgba.reserve((std::size_t)count * 4u);
    bool sorted = true;
    for(std::uint32_t i = 0; i < count; ++i, p += 8)
    {
        const std::uint32_t flat = ReadU32(p);
        if((std::size_t)flat * 4u + 4u > raw_bytes)
        {
            continue;
        }
        if(!flats.empty() && flat <= flats.back())
        {
            sorted = false;
        }
        flats.push_back(flat);
        rgba.insert(rgba.end(), p + 4, p + 8);
    }
    if(sorted)
    {
        return true;
    }
    std::vector<std::size_t> order(flats.size());
    for(std::size_t i = 0; i < order.size(); ++i)
    {
        order[i] = i;
    }
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return flats[a] < flats[b]; });
    std::vector<std::uint32_t> f2;
    std::vector<unsigned char> c2;
    f2.reserve(order.size());
    c2.reserve(order.size() * 4u);
    for(std::size_t i : order)
    {
        if(!f2.empty() && f2.back() == flats[i])
        {
            continue;
        }
        f2.push_back(flats[i]);
        c2.insert(c2.end(), rgba.begin() + (std::ptrdiff_t)(i * 4u), rgba.begin() + (std::ptrdiff_t)(i * 4u + 4u));
    }
    flats.swap(f2);
    rgba.swap(c2);
    return true;
}

namespace RoomSampleFrameDecoder
{
bool Apply(const unsigned char* data, std::size_t size)
{
    static std::mutex mu;
    static int last_size_x = -1;
    static int last_size_y = -1;
    static int last_size_z = -1;
    static unsigned long long last_fail_log_ms = 0;

    std::lock_guard<std::mutex> lock(mu);
    RoomSampleFrameProtocol::FrameHeader hdr{};
    std::vector<std::uint32_t> flats;
    std::vector<unsigned char> rgba;
    if(!Decode(data, size, hdr, flats, rgba))
    {
        const unsigned long long now = NowMs();
        if(now - last_fail_log_ms > 8000ULL)
        {
            last_fail_log_ms = now;
            LOG_WARNING("[3DSpatial] Minecraft: ignored a malformed Room Ambilight frame (%zu bytes)", size);
        }
        return false;
    }
    if(last_size_x < 0)
    {
        LOG_INFO("[3DSpatial] Minecraft: first Room Ambilight frame received (%dx%dx%d)", hdr.size_x, hdr.size_y, hdr.size_z);
    }
    else if(hdr.size_x != last_size_x || hdr.size_y != last_size_y || hdr.size_z != last_size_z)
    {
        LOG_INFO("[3DSpatial] Minecraft: Room Ambilight grid %dx%dx%d -> %dx%dx%d", last_size_x, last_size_y,
                 last_size_z, hdr.size_x, hdr.size_y, hdr.size_z);
    }
    last_size_x = hdr.size_x;
    last_size_y = hdr.size_y;
    last_size_z = hdr.size_z;
    GameTelemetryBridge::ApplyRoomSampleFrame(hdr, std::move(flats), std::move(rgba));
    return true;
}
}
