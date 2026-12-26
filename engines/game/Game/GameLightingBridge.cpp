// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameLightingBridge.h"

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <mutex>
#include <utility>

namespace GameLightingBridge
{

/** A different source may take the room only after the current one has been silent this long.
 *  Short, so a game started right after another shows at once; two games sending together only
 *  need a brief hold to stop flicker. */
constexpr unsigned long long kSourceHandoverMs = 200;

/** Frames closer together than this belong to one picture (NONE, then the new effect). */
constexpr unsigned long long kSamePictureMs = 15;
/** Longer gaps are pauses, not the game's frame rate: fade the next picture in quickly. */
constexpr unsigned long long kSlowestFrameMs = 400;
constexpr unsigned int kAfterPauseBlendMs = 100;

/** An event sent again after this long is a new one; before that it is the same one still going. */
constexpr unsigned long long kEventMs = 1200;

/** A source quiet for longer than this is no longer live. */
constexpr unsigned long long kConnectedMs = 5000;

static std::atomic<std::uint64_t> g_revision{0};
static std::mutex g_mutex; /* guards everything below */
static Stats g_stats;
static LightingSnapshot g_snapshot;
static std::map<std::string, std::string> g_preferred;

static unsigned long long NowMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

static std::string Lower(std::string s)
{
    for(char& c : s)
    {
        c = (char)std::tolower((unsigned char)c);
    }
    return s;
}

std::string SystemOf(const std::string& source)
{
    static const std::map<std::string, std::string> kByPrefix = {
        {"logi", "logitech"}, {"lfx", "lightfx"}, {"cg", "icue"}, {"msi", "msi"}};
    const std::string s = Lower(source);
    if(s.compare(0, 4, "ambx") == 0) /* amBX, amBX.update, amBX:game.exe */
    {
        return "ambx";
    }
    const std::map<std::string, std::string>::const_iterator it = kByPrefix.find(s.substr(0, s.find(':')));
    return it != kByPrefix.end() ? it->second : "chroma";
}

std::string GameOf(const std::string& source)
{
    std::string s = Lower(source);
    const std::size_t colon = s.find(':');
    if(colon != std::string::npos)
    {
        s.erase(0, colon + 1);
    }
    if(s.size() > 4 && s.compare(s.size() - 4, 4, ".exe") == 0)
    {
        s.erase(s.size() - 4);
    }
    /* Long names are cut to fit and end in a hash: "...#abcd". */
    const std::size_t hash = s.rfind('#');
    if(hash != std::string::npos && s.size() - hash == 5)
    {
        s.erase(hash);
    }
    return s;
}

/** The same source, or two of amBX's. "logi:Terraria.exe" and "lfx:Terraria.exe" are two owners:
 *  their pictures must not mix. */
static bool SameOwner(const std::string& a, const std::string& b)
{
    return Lower(a) == Lower(b) || (SystemOf(a) == "ambx" && SystemOf(b) == "ambx");
}

/** `ended_by` may be a plain exe name while the source has a prefix and is cut to 23 characters. */
static bool EndedBy(const std::string& ended_by, const std::string& source)
{
    if(SameOwner(ended_by, source))
    {
        return true;
    }
    const std::string a = GameOf(ended_by);
    const std::string b = GameOf(source);
    if(a.empty() || b.empty())
    {
        return false;
    }
    const std::string& shorter = a.size() <= b.size() ? a : b;
    const std::string& longer = a.size() <= b.size() ? b : a;
    return a == b || (shorter.size() >= 8 && longer.compare(0, shorter.size(), shorter) == 0);
}

/** Average of the lit cells. */
static void UpdateAverage(DeviceSample& sample)
{
    const std::size_t cells = (std::size_t)sample.grid_rows * (std::size_t)sample.grid_cols;
    double ar = 0.0, ag = 0.0, ab = 0.0;
    int an = 0;
    for(std::size_t i = 0; i < cells; ++i)
    {
        const std::uint8_t r = sample.grid_rgb[i * 3u + 0];
        const std::uint8_t g = sample.grid_rgb[i * 3u + 1];
        const std::uint8_t b = sample.grid_rgb[i * 3u + 2];
        if(r == 0 && g == 0 && b == 0)
            continue;
        ar += r;
        ag += g;
        ab += b;
        ++an;
    }
    const double scale = an > 0 ? 1.0 / (255.0 * (double)an) : 0.0;
    sample.r = (float)(ar * scale);
    sample.g = (float)(ag * scale);
    sample.b = (float)(ab * scale);
}

static bool BlendDevice(DeviceSample& sample, unsigned long long now_ms)
{
    const unsigned long long age = now_ms > sample.received_ms ? now_ms - sample.received_ms : 0;
    if(!sample.has_grid || age >= sample.blend_ms)
        return false;
    const int part = (int)(age * 256u / sample.blend_ms);
    const std::size_t bytes = (std::size_t)sample.grid_rows * (std::size_t)sample.grid_cols * 3u;
    for(std::size_t i = 0; i < bytes; ++i)
    {
        const int from = sample.from_rgb[i];
        sample.grid_rgb[i] = (std::uint8_t)(from + ((int)sample.grid_rgb[i] - from) * part / 256);
    }
    UpdateAverage(sample);
    return true;
}

/** Text from a fixed-size field that need not end in a zero. */
static std::string FieldText(const char* p, std::size_t size)
{
    std::size_t length = 0;
    while(length < size && p[length] != '\0')
    {
        ++length;
    }
    return std::string(p, length);
}

/** One game has the room at a time: the one sending keeps it until it has been quiet for a moment.
 *  The user's preferred system for a game takes over at once, and keeps the room from the others. */
static bool MayTakeRoom(const std::string& source)
{
    const std::map<std::string, std::string>::const_iterator preferred = g_preferred.find(GameOf(source));
    if(preferred != g_preferred.end())
    {
        if(SystemOf(source) == preferred->second)
        {
            return true;
        }
        if(SystemOf(g_snapshot.source) == preferred->second)
        {
            return false;
        }
    }
    return NowMs() - g_snapshot.received_ms >= kSourceHandoverMs;
}

static void TakeDeviceGrid(const GameLightingFormat::DeviceGridHeader& hdr, const char* pixels, bool blend)
{
    DeviceSample& out = g_snapshot.devices[hdr.device_id];
    const unsigned long long now = NowMs();
    if(blend && out.has_grid)
    {
        BlendDevice(out, now);
        for(std::size_t row = 0; row < hdr.rows; ++row)
        {
            for(std::size_t col = 0; col < hdr.cols; ++col)
            {
                const std::size_t old_cell = row * out.grid_rows / hdr.rows * out.grid_cols +
                                             col * out.grid_cols / hdr.cols;
                std::memcpy(&out.from_rgb[(row * hdr.cols + col) * 3u], &out.grid_rgb[old_cell * 3u], 3u);
            }
        }
        const unsigned long long gap = now - out.received_ms;
        if(gap >= kSamePictureMs)
        {
            out.blend_ms = gap > kSlowestFrameMs ? kAfterPauseBlendMs : (unsigned int)gap;
        }
    }
    else
    {
        out.blend_ms = 0;
    }
    out.received_ms = now;
    out.active = (hdr.flags & GameLightingFormat::kDeviceGridFlagActive) != 0;
    out.has_grid = out.active;
    out.grid_rows = hdr.rows;
    out.grid_cols = hdr.cols;
    out.grid_rgb.fill(0);
    std::memcpy(out.grid_rgb.data(), pixels, (std::size_t)hdr.rows * hdr.cols * 3u);
    UpdateAverage(out);

    g_snapshot.has_devices = true;
    g_snapshot.sequence = hdr.sequence;
    g_snapshot.timestamp_ms = hdr.timestamp_ms;
}

static void TakeAmbxAux(const std::uint8_t* levels, const std::uint8_t* waves)
{
    for(std::size_t i = 0; i < 9; ++i)
    {
        g_snapshot.ambx_fan[i] = levels[i * 3u + 0] / 255.f;
        g_snapshot.ambx_rumble[i] = levels[i * 3u + 1] / 255.f;
        g_snapshot.ambx_rumble_speed[i] = levels[i * 3u + 2] / 255.f;
        g_snapshot.ambx_rumble_wave[i] = waves ? waves[i] : (std::uint8_t)0;
    }
    g_snapshot.has_ambx_aux = true;
    g_snapshot.has_ambx_waveforms = waves != nullptr;
}

static void TakeSemanticCue(const GameLightingFormat::SemanticCueHeader& hdr, const char* entries)
{
    const unsigned long long now = NowMs();
    const SemanticCueSample& before = g_snapshot.semantic_cue;
    SemanticCueSample cue;
    cue.present = true;
    cue.has_wash = (hdr.flags & GameLightingFormat::kSemanticCueFlagHasWash) != 0;
    cue.winner_kind = hdr.winner_kind;
    cue.winner_priority = hdr.winner_priority;
    cue.wash_r = hdr.wash_r;
    cue.wash_g = hdr.wash_g;
    cue.wash_b = hdr.wash_b;
    cue.game = FieldText(hdr.game, sizeof(hdr.game));
    cue.winner = FieldText(hdr.winner, sizeof(hdr.winner));
    const bool event = cue.winner_kind == (std::uint8_t)GameLightingFormat::SemanticCueKind::Event;
    const bool going_on = before.present && before.winner == cue.winner &&
                          !(event && now - before.winner_since_ms >= kEventMs);
    cue.winner_since_ms = going_on ? before.winner_since_ms : now;
    for(std::size_t i = 0; i < hdr.active_count; ++i)
    {
        GameLightingFormat::SemanticCueActiveEntry entry{};
        std::memcpy(&entry, entries + i * sizeof(entry), sizeof(entry));
        cue.actives.push_back({FieldText(entry.name, sizeof(entry.name)), entry.kind, entry.priority});
    }

    /* Its colour also goes in as a keyboard of one cell: what the light choices are for. */
    DeviceSample& keyboard = g_snapshot.devices[(std::size_t)GameLightingFormat::DeviceId::Keyboard];
    keyboard = DeviceSample{};
    if(cue.has_wash)
    {
        keyboard.active = true;
        keyboard.has_grid = true;
        keyboard.grid_rows = 1;
        keyboard.grid_cols = 1;
        keyboard.grid_rgb[0] = cue.wash_r;
        keyboard.grid_rgb[1] = cue.wash_g;
        keyboard.grid_rgb[2] = cue.wash_b;
        UpdateAverage(keyboard);
        g_snapshot.has_devices = true;
    }
    g_snapshot.semantic_cue = std::move(cue);
    g_snapshot.sequence = hdr.sequence;
    g_snapshot.timestamp_ms = hdr.timestamp_ms;
}

bool IngestFrame(const char* data, std::size_t size)
{
    using namespace GameLightingFormat;
    std::lock_guard<std::mutex> guard(g_mutex);
    if(FrameSize(data, size) == 0)
    {
        g_stats.packets_error++;
        return false;
    }
    DeviceGridHeader hdr{};
    std::memcpy(&hdr, data, sizeof(hdr));
    std::string source = FieldText(hdr.source, sizeof(hdr.source));
    for(char& c : source)
    {
        if((unsigned char)c < 0x20 || (unsigned char)c > 0x7E)
        {
            c = '?';
        }
    }

    if(!source.empty())
    {
        g_stats.last_source = source;
        if(!g_snapshot.source.empty() && !SameOwner(source, g_snapshot.source))
        {
            if(!MayTakeRoom(source))
            {
                return true; /* a good frame, just not its turn: an error would make the game's side back off */
            }
            g_snapshot = LightingSnapshot{}; /* nothing of the last game's stays behind */
        }
        g_snapshot.source = source;
    }

    const char* const payload = data + kDeviceGridHeaderSize;
    switch((FrameType)hdr.frame_type)
    {
        case FrameType::DeviceGrid:
            /* amBX games send many small steps and time their own fades. */
            TakeDeviceGrid(hdr, payload, SystemOf(source) != "ambx");
            break;
        case FrameType::AmbxAux:
        {
            const std::uint8_t* const levels = reinterpret_cast<const std::uint8_t*>(payload);
            const bool waves = FrameSize(data, size) == kDeviceGridHeaderSize + kAmbxAuxLevels + kAmbxAuxWaves;
            TakeAmbxAux(levels, waves ? levels + kAmbxAuxLevels : nullptr);
            break;
        }
        case FrameType::SemanticCue:
        {
            SemanticCueHeader cue{};
            std::memcpy(&cue, data, sizeof(cue));
            TakeSemanticCue(cue, data + kSemanticCueHeaderSize);
            break;
        }
    }
    g_snapshot.received_ms = NowMs();
    g_stats.packets_valid++;
    g_revision.fetch_add(1, std::memory_order_relaxed);
    return true;
}

LightingSnapshot GetSnapshot()
{
    std::lock_guard<std::mutex> guard(g_mutex);
    return g_snapshot;
}

bool BlendFrames(LightingSnapshot& snap, unsigned long long now_ms)
{
    bool running = false;
    for(DeviceSample& sample : snap.devices)
    {
        running |= BlendDevice(sample, now_ms);
    }
    return running;
}

std::uint64_t DataRevision()
{
    return g_revision.load(std::memory_order_relaxed);
}

Stats GetStats()
{
    std::lock_guard<std::mutex> guard(g_mutex);
    return g_stats;
}

unsigned long long SnapshotAgeMs()
{
    std::lock_guard<std::mutex> guard(g_mutex);
    return g_snapshot.HasContent() ? NowMs() - g_snapshot.received_ms : ~0ull;
}

bool IsConnected()
{
    return SnapshotAgeMs() <= kConnectedMs;
}

void ClearSnapshot(const std::string& ended_by)
{
    std::lock_guard<std::mutex> guard(g_mutex);
    /* A source that does not have the room must not darken it when it ends. */
    if(!ended_by.empty() && !g_snapshot.source.empty() && !EndedBy(ended_by, g_snapshot.source))
    {
        return;
    }
    g_snapshot = LightingSnapshot{};
    g_stats.last_source.clear();
    g_revision.fetch_add(1, std::memory_order_relaxed);
}

void SetPreferredSystems(const std::map<std::string, std::string>& by_game)
{
    std::lock_guard<std::mutex> guard(g_mutex);
    g_preferred = by_game;
}

} // namespace GameLightingBridge
