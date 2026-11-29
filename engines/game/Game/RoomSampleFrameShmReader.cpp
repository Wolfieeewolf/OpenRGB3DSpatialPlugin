// SPDX-License-Identifier: GPL-2.0-or-later

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "RoomSampleFrameShmReader.h"
#include "RoomSampleFrameProtocol.h"
#include "RoomSampleShmPaths.h"
#include "GameTelemetryBridge.h"
#include "PluginLog.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cstddef>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <fstream>
#endif

namespace
{
static unsigned long long NowMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

#ifdef _WIN32
/* The mod's frame file stays mapped between calls (it is 8 MiB; the frame in it is a few KB).
   Reopened when it cannot be read, or when no new frame has shown up for a while (the mod may
   have recreated the file). */
struct FrameMapping
{
    HANDLE file = INVALID_HANDLE_VALUE;
    HANDLE mapping = nullptr;
    const unsigned char* view = nullptr;
    std::size_t size = 0;
    unsigned long long opened_ms = 0;
    unsigned long long last_attempt_ms = 0;
};

static void CloseFrameMapping(FrameMapping& m)
{
    if(m.view)
    {
        UnmapViewOfFile(m.view);
    }
    if(m.mapping)
    {
        CloseHandle(m.mapping);
    }
    if(m.file != INVALID_HANDLE_VALUE)
    {
        CloseHandle(m.file);
    }
    m = FrameMapping{};
}

static bool EnsureFrameMapping(FrameMapping& m, unsigned long long now)
{
    if(m.view)
    {
        return true;
    }
    if(now - m.last_attempt_ms < 500ULL)
    {
        return false; /* do not hammer the file system while the game is not running */
    }
    m.last_attempt_ms = now;
    const std::wstring path = RoomSampleShmPaths::FrameFilePathW();
    HANDLE file = CreateFileW(path.c_str(),
                              GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr,
                              OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if(file == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    LARGE_INTEGER file_size{};
    if(!GetFileSizeEx(file, &file_size) || file_size.QuadPart < (LONGLONG)RoomSampleFrameProtocol::kFrameHeaderBytes)
    {
        CloseHandle(file);
        return false;
    }
    const std::size_t size =
        (std::size_t)std::min<std::int64_t>(file_size.QuadPart, (std::int64_t)RoomSampleFrameProtocol::kShmTotalBytes);
    HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if(mapping == nullptr)
    {
        CloseHandle(file);
        return false;
    }
    void* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, size);
    if(view == nullptr)
    {
        CloseHandle(mapping);
        CloseHandle(file);
        return false;
    }
    m.file = file;
    m.mapping = mapping;
    m.view = static_cast<const unsigned char*>(view);
    m.size = size;
    m.opened_ms = now;
    return true;
}

enum class FrameRead
{
    NewFrame,  /* out_bytes holds header + payload */
    Unchanged, /* same frame as last time */
    Busy,      /* the writer kept the frame locked; try next time */
    Invalid    /* not a frame file (any more): map it again */
};

/* Header first (seqlock); if it names a frame other than last_frame_id, copy just the header and
   its payload, then check the writer did not move meanwhile. */
static FrameRead ReadNewFrameBytes(FrameMapping& m, std::uint32_t last_frame_id, std::vector<unsigned char>& out_bytes)
{
    using RoomSampleFrameProtocol::FrameHeader;
    out_bytes.clear();
    const volatile std::uint32_t* seq_ptr =
        reinterpret_cast<const volatile std::uint32_t*>(m.view + offsetof(FrameHeader, sequence));
    for(int attempt = 0; attempt < 8; ++attempt)
    {
        const std::uint32_t seq1 = *seq_ptr;
        if(seq1 & 1u)
        {
            std::this_thread::yield();
            continue;
        }
        FrameHeader hdr{};
        std::memcpy(&hdr, m.view, sizeof(hdr));
        if(hdr.magic != RoomSampleFrameProtocol::kFrameMagic)
        {
            return *seq_ptr == seq1 ? FrameRead::Invalid : FrameRead::Busy;
        }
        if(hdr.frame_id == last_frame_id)
        {
            if(*seq_ptr == seq1)
            {
                return FrameRead::Unchanged;
            }
            continue;
        }
        std::size_t total = sizeof(hdr);
        if(hdr.header_bytes == RoomSampleFrameProtocol::kFrameHeaderBytes &&
           (std::size_t)hdr.header_bytes + hdr.rgba_stored_size <= m.size)
        {
            total = (std::size_t)hdr.header_bytes + hdr.rgba_stored_size;
        }
        out_bytes.resize(total);
        std::memcpy(out_bytes.data(), m.view, total);
        if(*seq_ptr == seq1)
        {
            return FrameRead::NewFrame;
        }
        std::this_thread::yield();
    }
    out_bytes.clear();
    return FrameRead::Busy;
}
#else
/* The mod maps the same file; a plain read sees its writes through the page cache. Reads only
   the header and the payload it names, then checks the sequence did not move meanwhile. */
static bool ReadMappedOrFileBytes(const std::string& path, std::vector<unsigned char>& out_bytes)
{
    using RoomSampleFrameProtocol::FrameHeader;
    out_bytes.clear();
    std::ifstream file(path, std::ios::binary);
    if(!file)
    {
        return false;
    }
    FrameHeader hdr{};
    if(!file.read(reinterpret_cast<char*>(&hdr), sizeof(hdr)) || (hdr.sequence & 1u))
    {
        return false;
    }
    std::size_t total = sizeof(hdr);
    if(hdr.header_bytes == RoomSampleFrameProtocol::kFrameHeaderBytes &&
       (std::size_t)hdr.header_bytes + hdr.rgba_stored_size <= RoomSampleFrameProtocol::kShmTotalBytes)
    {
        total = (std::size_t)hdr.header_bytes + hdr.rgba_stored_size;
    }
    out_bytes.resize(total);
    std::memcpy(out_bytes.data(), &hdr, sizeof(hdr));
    if(total > sizeof(hdr) &&
       !file.read(reinterpret_cast<char*>(out_bytes.data() + sizeof(hdr)), (std::streamsize)(total - sizeof(hdr))))
    {
        out_bytes.clear();
        return false;
    }
    std::uint32_t sequence_after = 0;
    file.seekg((std::streamoff)offsetof(FrameHeader, sequence));
    if(!file.read(reinterpret_cast<char*>(&sequence_after), sizeof(sequence_after)) ||
       sequence_after != hdr.sequence)
    {
        out_bytes.clear();
        return false;
    }
    return true;
}
#endif

static bool PeekFrameId(const unsigned char* base, std::size_t view_size, std::uint32_t& frame_id_out)
{
    if(base == nullptr || view_size < RoomSampleFrameProtocol::kFrameHeaderBytes)
    {
        return false;
    }
    RoomSampleFrameProtocol::FrameHeader hdr{};
    std::uint32_t seq1 = 0;
    std::uint32_t seq2 = 0;
    for(int attempt = 0; attempt < 4; ++attempt)
    {
        seq1 = *reinterpret_cast<const std::uint32_t*>(base + offsetof(RoomSampleFrameProtocol::FrameHeader, sequence));
        if(seq1 & 1u)
        {
            std::this_thread::yield();
            continue;
        }
        std::memcpy(&hdr, base, sizeof(RoomSampleFrameProtocol::FrameHeader));
        seq2 = *reinterpret_cast<const std::uint32_t*>(base + offsetof(RoomSampleFrameProtocol::FrameHeader, sequence));
        if(seq1 == seq2 && !(seq2 & 1u))
        {
            if(hdr.magic != RoomSampleFrameProtocol::kFrameMagic)
            {
                return false;
            }
            frame_id_out = hdr.frame_id;
            return true;
        }
        std::this_thread::yield();
    }
    return false;
}

static bool ReadSnapshot(const unsigned char* base,
                         std::size_t view_size,
                         RoomSampleFrameProtocol::FrameHeader& hdr_out,
                         std::vector<std::uint32_t>& flats_out,
                         std::vector<unsigned char>& rgba_out)
{
    if(base == nullptr || view_size < RoomSampleFrameProtocol::kFrameHeaderBytes)
    {
        return false;
    }

    RoomSampleFrameProtocol::FrameHeader hdr{};
    std::uint32_t seq1 = 0;
    std::uint32_t seq2 = 0;
    bool hdr_ok = false;

    for(int attempt = 0; attempt < 6; ++attempt)
    {
        seq1 = *reinterpret_cast<const std::uint32_t*>(base + offsetof(RoomSampleFrameProtocol::FrameHeader, sequence));
        if(seq1 & 1u)
        {
            std::this_thread::yield();
            continue;
        }
        std::memcpy(&hdr, base, sizeof(RoomSampleFrameProtocol::FrameHeader));
        seq2 = *reinterpret_cast<const std::uint32_t*>(base + offsetof(RoomSampleFrameProtocol::FrameHeader, sequence));
        if(seq1 == seq2 && !(seq2 & 1u))
        {
            hdr_ok = true;
            break;
        }
        std::this_thread::yield();
    }

    if(!hdr_ok)
    {
        return false;
    }

    hdr_out = hdr;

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

    const std::size_t payload_off = hdr.header_bytes;
    if(hdr.rgba_stored_size == 0 || payload_off + hdr.rgba_stored_size > view_size)
    {
        return false;
    }

    const unsigned char* payload = base + payload_off;
    // Sparse LED payload only — dense/LZ4 frames are not accepted (current mod contract).
    if((hdr.flags & RoomSampleFrameProtocol::kFlagSparseLedTexels) == 0)
    {
        return false;
    }
    if(hdr.rgba_stored_size < 4u)
    {
        return false;
    }
    const std::uint32_t count = (std::uint32_t)payload[0]
                                | ((std::uint32_t)payload[1] << 8)
                                | ((std::uint32_t)payload[2] << 16)
                                | ((std::uint32_t)payload[3] << 24);
    const std::size_t need = RoomSampleFrameProtocol::SparseLedPayloadBytes(count);
    if(count > RoomSampleFrameProtocol::kMaxImportantCells || need != hdr.rgba_stored_size)
    {
        return false;
    }
    /* LED texels only, as sent: (flat, rgba) pairs, kept sorted by flat for lookups. */
    const unsigned char* p = payload + 4;
    flats_out.clear();
    rgba_out.clear();
    flats_out.reserve(count);
    rgba_out.reserve((std::size_t)count * 4u);
    bool sorted = true;
    for(std::uint32_t i = 0; i < count; ++i)
    {
        const std::uint32_t flat = (std::uint32_t)p[0]
                                  | ((std::uint32_t)p[1] << 8)
                                  | ((std::uint32_t)p[2] << 16)
                                  | ((std::uint32_t)p[3] << 24);
        p += 4;
        if((std::size_t)flat * 4u + 4u <= raw_bytes)
        {
            if(!flats_out.empty() && flat <= flats_out.back())
            {
                sorted = false;
            }
            flats_out.push_back(flat);
            rgba_out.insert(rgba_out.end(), p, p + 4);
        }
        p += 4;
    }
    if(!sorted)
    {
        std::vector<std::size_t> order(flats_out.size());
        for(std::size_t i = 0; i < order.size(); ++i)
        {
            order[i] = i;
        }
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return flats_out[a] < flats_out[b]; });
        std::vector<std::uint32_t> f2;
        std::vector<unsigned char> c2;
        f2.reserve(order.size());
        c2.reserve(order.size() * 4u);
        for(std::size_t i : order)
        {
            if(!f2.empty() && f2.back() == flats_out[i])
            {
                continue;
            }
            f2.push_back(flats_out[i]);
            c2.insert(c2.end(), rgba_out.begin() + (std::ptrdiff_t)(i * 4u), rgba_out.begin() + (std::ptrdiff_t)(i * 4u + 4u));
        }
        flats_out.swap(f2);
        rgba_out.swap(c2);
    }
    return true;
}
}

namespace
{
/* Shared by the poll thread, the UDP thread and the UI thread: each frame is read and applied once. */
std::mutex g_reader_mu;
#ifdef _WIN32
FrameMapping g_mapping;
#endif
}

RoomSampleFrameShmReader::RoomSampleFrameShmReader() = default;

RoomSampleFrameShmReader::~RoomSampleFrameShmReader()
{
    Stop();
}

void RoomSampleFrameShmReader::Start()
{
    if(running_.exchange(true))
    {
        return;
    }
    thread_ = std::thread(&RoomSampleFrameShmReader::PollLoop, this);
}

void RoomSampleFrameShmReader::Stop()
{
    if(!running_.exchange(false))
    {
        return;
    }
    if(thread_.joinable())
    {
        thread_.join();
    }
#ifdef _WIN32
    /* Let go of the file so the mod can resize or recreate it. */
    std::lock_guard<std::mutex> lock(g_reader_mu);
    CloseFrameMapping(g_mapping);
#endif
}

bool RoomSampleFrameShmReader::TryApplyLatest()
{
    std::lock_guard<std::mutex> lock(g_reader_mu);
    static std::uint32_t last_applied_frame_id = 0;
    static int last_size_x = -1;
    static int last_size_y = -1;
    static int last_size_z = -1;
    static unsigned long long last_fail_log_ms = 0;
    static unsigned long long last_missing_log_ms = 0;
    static unsigned long long last_new_frame_ms = 0;
    static std::vector<unsigned char> file_bytes;
    static std::vector<unsigned char> rgba;
    static std::vector<std::uint32_t> flats;

    const unsigned long long now = NowMs();
#ifdef _WIN32
    FrameMapping& mapping = g_mapping;
    /* No new frame for 3 s: the mod may have recreated the file; map it again. */
    if(mapping.view && now - std::max(last_new_frame_ms, mapping.opened_ms) > 3000ULL)
    {
        CloseFrameMapping(mapping);
    }
    if(!EnsureFrameMapping(mapping, now))
    {
        if(now - last_missing_log_ms > 15000ULL)
        {
            last_missing_log_ms = now;
            LOG_INFO("[3DSpatial] waiting for room sample SHM file from Minecraft mod");
        }
        return false;
    }
    const FrameRead read = ReadNewFrameBytes(mapping, last_applied_frame_id, file_bytes);
    if(read == FrameRead::Invalid)
    {
        CloseFrameMapping(mapping);
        return false;
    }
    if(read != FrameRead::NewFrame)
    {
        return false; /* unchanged, or the writer is mid-frame: next call */
    }
#else
    const std::string path = RoomSampleShmPaths::FrameFilePath();
    if(!ReadMappedOrFileBytes(path, file_bytes))
    {
        if(now - last_missing_log_ms > 15000ULL)
        {
            last_missing_log_ms = now;
            LOG_INFO("[3DSpatial] waiting for room sample SHM file from Minecraft mod");
        }
        return false;
    }

    std::uint32_t peeked_frame_id = 0;
    if(PeekFrameId(file_bytes.data(), file_bytes.size(), peeked_frame_id) &&
       peeked_frame_id == last_applied_frame_id)
    {
        return false;
    }
#endif

    RoomSampleFrameProtocol::FrameHeader hdr{};
    if(!ReadSnapshot(file_bytes.data(), file_bytes.size(), hdr, flats, rgba))
    {
        if(now - last_fail_log_ms > 8000ULL)
        {
            last_fail_log_ms = now;
            LOG_WARNING("[3DSpatial] room sample SHM parse failed");
        }
        return false;
    }

    if(hdr.frame_id == last_applied_frame_id)
    {
        return false;
    }

    const bool first = last_size_x < 0;
    const bool grid_changed = hdr.size_x != last_size_x || hdr.size_y != last_size_y || hdr.size_z != last_size_z;
    if(first)
    {
        LOG_INFO("[3DSpatial] room sample SHM frame received (id %u, %dx%dx%d)",
                 hdr.frame_id,
                 hdr.size_x,
                 hdr.size_y,
                 hdr.size_z);
    }
    else if(grid_changed)
    {
        LOG_INFO("[3DSpatial] room sample SHM grid updated: %dx%dx%d -> %dx%dx%d (frame id %u)",
                 last_size_x,
                 last_size_y,
                 last_size_z,
                 hdr.size_x,
                 hdr.size_y,
                 hdr.size_z,
                 hdr.frame_id);
    }

    last_size_x = hdr.size_x;
    last_size_y = hdr.size_y;
    last_size_z = hdr.size_z;
    last_applied_frame_id = hdr.frame_id;
    last_new_frame_ms = now;
    GameTelemetryBridge::ApplyRoomSampleShmFrame(hdr, std::move(flats), std::move(rgba));
    GameTelemetryBridge::NotifyTelemetryDataUpdated();
    return true;
}

void RoomSampleFrameShmReader::PollLoop()
{
    while(running_.load())
    {
        TryApplyLatest();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}
