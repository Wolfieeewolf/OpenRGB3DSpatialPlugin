// SPDX-License-Identifier: GPL-2.0-or-later
//
// GW01 frame builder → OpenRGB SDK push (async). No UDP.

#include "gw_udp_emit.h"
#include "gw_sdk_client.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <vector>

namespace
{
constexpr char kMagic[4] = {'G', 'W', '0', '1'};
constexpr std::uint8_t kDeviceCount = 7;
constexpr std::uint8_t kFrameDeviceGrid = 2;
constexpr std::uint8_t kFrameAmbxAux = 3;
constexpr std::uint8_t kFrameSemanticCue = 4;
constexpr std::uint8_t kMaxRows = 16;
constexpr std::uint8_t kMaxCols = 32;
constexpr std::uint16_t kMaxCells = static_cast<std::uint16_t>(kMaxRows) * kMaxCols;
constexpr std::uint8_t kGridFlagActive = 1u;
constexpr std::uint8_t kSemanticCueFlagHasWash = 1u;
constexpr std::uint8_t kMaxSemanticCueActives = 16;
constexpr unsigned long long kFlushIntervalMs = 15;

#pragma pack(push, 1)
struct DeviceGridHeader
{
    char magic[4];
    std::uint32_t sequence;
    std::uint64_t timestamp_ms;
    std::uint8_t frame_type;
    char source[24];
    std::uint8_t device_id;
    std::uint8_t rows;
    std::uint8_t cols;
    std::uint8_t flags;
};

struct SemanticCueHeader
{
    char magic[4];
    std::uint32_t sequence;
    std::uint64_t timestamp_ms;
    std::uint8_t frame_type;
    char source[24];
    std::uint8_t winner_kind;
    std::uint8_t winner_priority;
    std::uint8_t active_count;
    std::uint8_t flags;
    char game[32];
    char winner[48];
    std::uint8_t wash_r;
    std::uint8_t wash_g;
    std::uint8_t wash_b;
    std::uint8_t reserved;
};

struct SemanticCueActiveEntry
{
    char name[40];
    std::uint8_t kind;
    std::uint8_t priority;
    std::uint8_t reserved[2];
};
#pragma pack(pop)

static_assert(sizeof(DeviceGridHeader) == 45, "grid header size");
static_assert(sizeof(SemanticCueHeader) == 129, "semantic cue header size");
static_assert(sizeof(SemanticCueActiveEntry) == 44, "semantic cue active entry size");

struct DeviceGridState
{
    bool dirty = false;
    bool active = false;
    std::uint8_t rows = 0;
    std::uint8_t cols = 0;
    std::uint8_t rgb[kMaxCells * 3]{};
};

std::atomic<std::uint32_t> g_sequence{0};
std::mutex g_mutex;

DeviceGridState g_grids[kDeviceCount]{};
char g_source[24]{};
unsigned long long g_last_flush_ms = 0;
bool g_dirty = false;

/* AmbxAux co-flushed with grids (Defender SetLight: aux 1ms after must not drop grid). */
bool g_aux_dirty = false;
std::uint8_t g_aux_rgb[9 * 3]{};
std::uint8_t g_aux_waves[9]{};

static unsigned long long NowMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

static void ColorRefToRgb8(std::uint32_t color, std::uint8_t& r, std::uint8_t& g, std::uint8_t& b)
{
    r = (std::uint8_t)(color & 0xFF);
    g = (std::uint8_t)((color >> 8) & 0xFF);
    b = (std::uint8_t)((color >> 16) & 0xFF);
}

static bool AppendDeviceGridPacket(std::vector<char>& out, unsigned idx, const DeviceGridState& st)
{
    if(!st.active || st.rows == 0 || st.cols == 0)
        return true;

    const unsigned cells = (unsigned)st.rows * (unsigned)st.cols;
    if(cells == 0 || cells > kMaxCells)
        return false;

    const std::size_t off = out.size();
    out.resize(off + sizeof(DeviceGridHeader) + cells * 3u);
    DeviceGridHeader* hdr = reinterpret_cast<DeviceGridHeader*>(out.data() + off);
    std::memset(hdr, 0, sizeof(*hdr));
    std::memcpy(hdr->magic, kMagic, 4);
    hdr->sequence = ++g_sequence;
    hdr->timestamp_ms = NowMs();
    hdr->frame_type = kFrameDeviceGrid;
    std::memcpy(hdr->source, g_source, sizeof(hdr->source));
    hdr->device_id = (std::uint8_t)idx;
    hdr->rows = st.rows;
    hdr->cols = st.cols;
    hdr->flags = kGridFlagActive;
    std::memcpy(out.data() + off + sizeof(DeviceGridHeader), st.rgb, cells * 3u);
    return true;
}

/** Queue GW01 blob on the SDK worker (never blocks the game thread). */
static bool EmitBlob(const char* blob, int size)
{
    if(!blob || size <= 0)
        return true;
    return GwSdk::PushFramesAsync(blob, (std::size_t)size);
}

static bool AppendAmbxAuxPacket(std::vector<char>& out)
{
    if(!g_aux_dirty)
        return true;
    const std::size_t off = out.size();
    out.resize(off + sizeof(DeviceGridHeader) + 9u * 3u + 9u);
    DeviceGridHeader* hdr = reinterpret_cast<DeviceGridHeader*>(out.data() + off);
    std::memset(hdr, 0, sizeof(*hdr));
    std::memcpy(hdr->magic, kMagic, 4);
    hdr->sequence = ++g_sequence;
    hdr->timestamp_ms = NowMs();
    hdr->frame_type = kFrameAmbxAux;
    std::memcpy(hdr->source, g_source, sizeof(hdr->source));
    hdr->device_id = (std::uint8_t)GwUdp::DeviceId::Keyboard;
    hdr->rows = 1;
    hdr->cols = 9;
    hdr->flags = kGridFlagActive;
    std::memcpy(out.data() + off + sizeof(DeviceGridHeader), g_aux_rgb, 9u * 3u);
    std::memcpy(out.data() + off + sizeof(DeviceGridHeader) + 9u * 3u, g_aux_waves, 9u);
    return true;
}

static void FlushDevicesUnlocked()
{
    if(!g_dirty && !g_aux_dirty)
        return;

    std::vector<char> blob;
    blob.reserve(2048);
    bool build_ok = true;
    for(unsigned i = 0; i < kDeviceCount; ++i)
    {
        /* Re-send active grids whenever aux flushes so a lone aux push cannot
         * starve the plugin of DeviceGrid (RenderColor needs has_devices). */
        if(!g_grids[i].dirty && !(g_aux_dirty && g_grids[i].active))
            continue;
        if(!AppendDeviceGridPacket(blob, i, g_grids[i]))
        {
            build_ok = false;
            continue;
        }
    }
    if(!AppendAmbxAuxPacket(blob))
        build_ok = false;

    if(blob.empty())
    {
        if(build_ok)
        {
            g_last_flush_ms = NowMs();
            g_dirty = false;
            g_aux_dirty = false;
        }
        return;
    }

    if(EmitBlob(blob.data(), (int)blob.size()))
    {
        for(unsigned i = 0; i < kDeviceCount; ++i)
            g_grids[i].dirty = false;
        g_last_flush_ms = NowMs();
        g_dirty = false;
        g_aux_dirty = false;
    }
}

static void MaybeAutoFlushUnlocked()
{
    if(!g_dirty && !g_aux_dirty)
        return;
    const unsigned long long now = NowMs();
    if(g_last_flush_ms != 0 && (now - g_last_flush_ms) < kFlushIntervalMs)
        return;
    FlushDevicesUnlocked();
}

static void StoreGridUnlocked(unsigned idx,
                              const std::uint32_t* colors,
                              int rows,
                              int cols,
                              const char* source)
{
    if(idx >= kDeviceCount || !colors || rows <= 0 || cols <= 0)
        return;

    const int use_rows = std::min(rows, (int)kMaxRows);
    const int use_cols = std::min(cols, (int)kMaxCols);

    if(source)
    {
        std::memset(g_source, 0, sizeof(g_source));
        std::strncpy(g_source, source, sizeof(g_source) - 1);
    }

    DeviceGridState& st = g_grids[idx];
    st.active = true;
    st.rows = (std::uint8_t)use_rows;
    st.cols = (std::uint8_t)use_cols;
    std::memset(st.rgb, 0, sizeof(st.rgb));

    for(int row = 0; row < use_rows; ++row)
    {
        for(int col = 0; col < use_cols; ++col)
        {
            const std::uint32_t c = colors[row * cols + col];
            std::uint8_t r, g, b;
            ColorRefToRgb8(c, r, g, b);
            const unsigned off = ((unsigned)row * (unsigned)use_cols + (unsigned)col) * 3u;
            st.rgb[off + 0] = r;
            st.rgb[off + 1] = g;
            st.rgb[off + 2] = b;
        }
    }

    st.dirty = true;
    g_dirty = true;
    /* No auto-flush here — callers FlushDevices / EmitAmbxAux so grid+aux
     * can share one SDK blob (PushFramesAsync keeps only the latest pending). */
}

} // namespace

namespace GwUdp
{

void SetDeviceColorRef(DeviceId id, std::uint32_t color, const char* source)
{
    const std::uint32_t one = color;
    std::lock_guard<std::mutex> lock(g_mutex);
    StoreGridUnlocked(static_cast<unsigned>(id), &one, 1, 1, source);
    /* Chroma ApplyEffect only stores — must auto-flush or SDK never sees grids. */
    MaybeAutoFlushUnlocked();
}

void SetDeviceGridColorRef(DeviceId id,
                           const std::uint32_t* colors,
                           int rows,
                           int cols,
                           const char* source)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if(!colors || rows <= 0 || cols <= 0)
    {
        const std::uint32_t zero = 0;
        StoreGridUnlocked(static_cast<unsigned>(id), &zero, 1, 1, source);
        MaybeAutoFlushUnlocked();
        return;
    }
    StoreGridUnlocked(static_cast<unsigned>(id), colors, rows, cols, source);
    MaybeAutoFlushUnlocked();
}

void EmitAmbxAux(const float* fan9,
                 const float* rumble9,
                 const float* speed9,
                 const char* source,
                 const std::uint8_t* wave9)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if(source)
    {
        std::memset(g_source, 0, sizeof(g_source));
        std::strncpy(g_source, source, sizeof(g_source) - 1);
    }

    auto u8 = [](float v) -> std::uint8_t {
        if(v < 0.f)
            v = 0.f;
        if(v > 1.f)
            v = 1.f;
        return (std::uint8_t)(v * 255.f + 0.5f);
    };
    for(int i = 0; i < 9; ++i)
    {
        g_aux_rgb[i * 3 + 0] = fan9 ? u8(fan9[i]) : 0;
        g_aux_rgb[i * 3 + 1] = rumble9 ? u8(rumble9[i]) : 0;
        g_aux_rgb[i * 3 + 2] = speed9 ? u8(speed9[i] > 1.f ? 1.f : (speed9[i] < 0.f ? 0.f : speed9[i])) : 0;
        g_aux_waves[i] = wave9 ? wave9[i] : 0;
    }
    g_aux_dirty = true;
    /* Always flush with any cached grids — do not EmitBlob(aux) alone. */
    FlushDevicesUnlocked();
}

void FlushDevices(const char* source)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if(source)
    {
        std::memset(g_source, 0, sizeof(g_source));
        std::strncpy(g_source, source, sizeof(g_source) - 1);
    }
    FlushDevicesUnlocked();
}

void EmitSemanticCue(const char* source,
                     const char* game,
                     const char* winner,
                     CueKind winner_kind,
                     std::uint8_t winner_priority,
                     std::uint32_t wash_colorref,
                     bool has_wash,
                     const SemanticCueActive* actives,
                     std::uint8_t active_count)
{
    std::vector<char> blob;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if(source)
        {
            std::memset(g_source, 0, sizeof(g_source));
            std::strncpy(g_source, source, sizeof(g_source) - 1);
        }

        const std::uint8_t count =
            active_count > kMaxSemanticCueActives ? kMaxSemanticCueActives : active_count;
        blob.resize(sizeof(SemanticCueHeader) + (std::size_t)count * sizeof(SemanticCueActiveEntry));
        SemanticCueHeader* hdr = reinterpret_cast<SemanticCueHeader*>(blob.data());
        std::memset(hdr, 0, blob.size());
        std::memcpy(hdr->magic, kMagic, 4);
        hdr->sequence = ++g_sequence;
        hdr->timestamp_ms = NowMs();
        hdr->frame_type = kFrameSemanticCue;
        std::memcpy(hdr->source, g_source, sizeof(hdr->source));
        hdr->winner_kind = static_cast<std::uint8_t>(winner_kind);
        hdr->winner_priority = winner_priority;
        hdr->active_count = count;
        hdr->flags = has_wash ? kSemanticCueFlagHasWash : 0;
        if(game && game[0])
            std::strncpy(hdr->game, game, sizeof(hdr->game) - 1);
        if(winner && winner[0])
            std::strncpy(hdr->winner, winner, sizeof(hdr->winner) - 1);
        if(has_wash)
        {
            std::uint8_t r, g, b;
            ColorRefToRgb8(wash_colorref, r, g, b);
            hdr->wash_r = r;
            hdr->wash_g = g;
            hdr->wash_b = b;
        }
        auto* entries = reinterpret_cast<SemanticCueActiveEntry*>(blob.data() + sizeof(SemanticCueHeader));
        for(std::uint8_t i = 0; i < count; ++i)
        {
            if(!actives)
                break;
            const SemanticCueActive& a = actives[i];
            if(a.name && a.name[0])
                std::strncpy(entries[i].name, a.name, sizeof(entries[i].name) - 1);
            entries[i].kind = static_cast<std::uint8_t>(a.kind);
            entries[i].priority = a.priority;
        }
    }
    EmitBlob(blob.data(), (int)blob.size());
}

void ClearDevices()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    for(unsigned i = 0; i < kDeviceCount; ++i)
        g_grids[i] = DeviceGridState{};
    g_dirty = false;
    g_aux_dirty = false;
    std::memset(g_aux_rgb, 0, sizeof(g_aux_rgb));
    std::memset(g_aux_waves, 0, sizeof(g_aux_waves));
}

void PushEndSession(const char* source)
{
    char ended[24]{};
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for(unsigned i = 0; i < kDeviceCount; ++i)
            g_grids[i] = DeviceGridState{};
        g_dirty = false;
        g_aux_dirty = false;
        std::memset(g_aux_rgb, 0, sizeof(g_aux_rgb));
        std::memset(g_aux_waves, 0, sizeof(g_aux_waves));
        if(source && source[0])
        {
            std::memset(g_source, 0, sizeof(g_source));
            std::strncpy(g_source, source, sizeof(g_source) - 1);
            std::memcpy(ended, g_source, sizeof(ended));
        }
        else
        {
            std::memcpy(ended, g_source, sizeof(ended));
        }
    }
    /* Async so inject threads / DETACH do not block on TCP. */
    GwSdk::EndSessionAsync(ended[0] ? ended : nullptr);
}

} // namespace GwUdp
