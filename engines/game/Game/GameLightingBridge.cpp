// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameLightingBridge.h"
#include "GameLightingFormat.h"

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <string>

static std::atomic<std::uint64_t> g_lighting_data_revision{0};

static unsigned long long NowMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

/** A different source may take the room only after the current one has been silent this long.
 *  Keep this short: sequential wrapper tests (and game intros) used to lose ~1.5s of FX while
 *  the UI stayed on the previous vendor. Dual-feed flicker only needs a brief sticky window. */
constexpr unsigned long long kSourceHandoverMs = 200;

/** Frames closer together than this belong to one picture (NONE, then the new effect). */
constexpr unsigned long long kSamePictureMs = 15;
/** Longer gaps are pauses, not the game's frame rate: fade the next picture in quickly. */
constexpr unsigned long long kSlowestFrameMs = 400;
constexpr unsigned int kAfterPauseBlendMs = 100;

/** Group wire sources by vendor: every amBX variant is one owner, others are their own. */
static std::string LowerCopy(const std::string& s)
{
    std::string out = s;
    for(char& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

static bool IsAmbxFamily(const std::string& lower_source)
{
    return lower_source.compare(0, 4, "ambx") == 0;
}

/**
 * Strict owner check for arbitration and slot wiping: identical source, or both amBX
 * variants (amBX, amBX.update, amBX:exe). "logi:Terraria.exe" and "lfx:Terraria.exe"
 * are different vendors and must not merge their device slots.
 */
static bool SameOwner(const std::string& a, const std::string& b)
{
    const std::string la = LowerCopy(a);
    const std::string lb = LowerCopy(b);
    return la == lb || (IsAmbxFamily(la) && IsAmbxFamily(lb));
}

/** "amBX:Biahh.exe" / "logi:Terraria.exe" / "Terraria.exe" -> "biahh" / "terraria". */
static std::string BareGameName(const std::string& source)
{
    std::string s = LowerCopy(source);
    const std::size_t colon = s.find(':');
    if(colon != std::string::npos)
        s.erase(0, colon + 1);
    if(s.size() > 4 && s.compare(s.size() - 4, 4, ".exe") == 0)
        s.erase(s.size() - 4);
    const std::size_t hash = s.rfind('#');
    if(hash != std::string::npos && s.size() - hash == 5)
        s.erase(hash);
    return s;
}

/** Match GameWrapperCapture preferred_system ids. */
static std::string VendorSystemId(const std::string& source)
{
    const std::string s = LowerCopy(source);
    if(s.compare(0, 4, "ambx") == 0)
        return "ambx";
    if(s.compare(0, 5, "logi:") == 0)
        return "logitech";
    if(s.compare(0, 4, "lfx:") == 0)
        return "lightfx";
    if(s.compare(0, 3, "cg:") == 0)
        return "icue";
    if(s.compare(0, 4, "msi:") == 0)
        return "msi";
    return "chroma";
}

static std::string PreferredForKey(const std::map<std::string, std::string>& prefs, const std::string& game_key)
{
    if(game_key.empty())
        return "auto";
    const std::map<std::string, std::string>::const_iterator it = prefs.find(game_key);
    if(it == prefs.end() || it->second.empty())
        return "auto";
    const std::string id = LowerCopy(it->second);
    if(id == "auto" || id == "chroma" || id == "ambx" || id == "logitech" || id == "lightfx"
       || id == "icue" || id == "msi")
        return id;
    return "auto";
}

/**
 * Lenient match for end-of-session: the ender may be a bare exe (session watcher) while the
 * snapshot carries a vendor-prefixed, possibly 23-char-truncated name.
 */
static bool EndedSourceMatches(const std::string& ended_by, const std::string& snapshot_source)
{
    if(SameOwner(ended_by, snapshot_source))
        return true;
    const std::string a = BareGameName(ended_by);
    const std::string b = BareGameName(snapshot_source);
    if(a.empty() || b.empty())
        return false;
    if(a == b)
        return true;
    const std::string& shorter = a.size() <= b.size() ? a : b;
    const std::string& longer = a.size() <= b.size() ? b : a;
    return shorter.size() >= 8 && longer.compare(0, shorter.size(), shorter) == 0;
}

/** Average of the lit cells. */
static void UpdateAverage(GameLightingBridge::DeviceSample& sample)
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

static bool BlendDevice(GameLightingBridge::DeviceSample& sample, unsigned long long now_ms)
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

std::mutex GameLightingBridge::stats_mutex;
GameLightingBridge::Stats GameLightingBridge::stats;
GameLightingBridge::LightingSnapshot GameLightingBridge::snapshot;
std::map<std::string, std::string> GameLightingBridge::preferred_systems_;

GameLightingBridge::GameLightingBridge() = default;

GameLightingBridge::~GameLightingBridge() = default;

bool GameLightingBridge::Register(OpenRGBPluginAPIInterface* api)
{
    (void)api;
    return true;
}

void GameLightingBridge::Unregister(OpenRGBPluginAPIInterface* api)
{
    (void)api;
}

bool GameLightingBridge::IngestFrame(const char* data, std::size_t size)
{
    std::string source;
    bool superseded = false;
    if(!ProcessIncomingFrame(data, size, source, superseded))
        return false;
    /* A valid frame from a source that lost arbitration is consumed quietly: reporting
     * it as a failure made the client drop its socket and back off. */
    if(!superseded)
        g_lighting_data_revision.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool GameLightingBridge::ProcessIncomingFrame(const char* data,
                                              std::size_t size,
                                              std::string& out_source,
                                              bool& out_superseded)
{
    out_superseded = false;
    std::lock_guard<std::mutex> guard(stats_mutex);
    stats.packets_total++;

    if(!GameLightingFormat::IsMagic(data, size) || size < GameLightingFormat::kDeviceGridHeaderSize)
    {
        stats.packets_error++;
        return false;
    }

    const GameLightingFormat::FrameType frame_type =
        static_cast<GameLightingFormat::FrameType>(static_cast<std::uint8_t>(data[16]));

    char src_buf[25]{};
    std::memcpy(src_buf, data + 17, 24);
    src_buf[24] = '\0';
    for(char& ch : src_buf)
    {
        if(ch != '\0' && (static_cast<unsigned char>(ch) < 0x20 || static_cast<unsigned char>(ch) > 0x7E))
            ch = '?';
    }
    out_source = src_buf;

    GameLightingFormat::DeviceGridHeader hdr{};
    std::memcpy(&hdr, data, sizeof(hdr));

    /* Session model: idle (empty snapshot) → one owner in-game → ClearSnapshot on
     * pkt 13 → idle. Two games feeding at once used to wipe the snapshot on every
     * source flip; the current source keeps the room while it is still sending, and
     * a different vendor/game only takes over after a short quiet window. Empty
     * snapshot = clean start (no arbitration). amBX-family sources count as one owner.
     * preferred_system: matching vendor may take over immediately; non-matching is
     * held off while the preferred owner is still fresh (fallback after sticky). */
    const bool new_owner =
        !out_source.empty() && !snapshot.source.empty() && !SameOwner(out_source, snapshot.source);
    if(new_owner && snapshot.received_ms != 0)
    {
        const std::string game_key = BareGameName(out_source);
        const std::string pref = PreferredForKey(preferred_systems_, game_key);
        const std::string in_vendor = VendorSystemId(out_source);
        const std::string cur_vendor = VendorSystemId(snapshot.source);
        const bool pref_active = pref != "auto";
        const bool incoming_preferred = pref_active && in_vendor == pref;
        const bool current_preferred = pref_active && cur_vendor == pref;

        if(incoming_preferred)
        {
            /* User chose this system — take the room now. */
        }
        else
        {
            const unsigned long long now = NowMs();
            const unsigned long long age = now >= snapshot.received_ms ? now - snapshot.received_ms : 0;
            const bool block = current_preferred || age < kSourceHandoverMs;
            if(block)
            {
                out_superseded = true;
                if(!out_source.empty())
                    stats.last_source = out_source;
                return true;
            }
        }
    }

    /* New owner — drop the previous game's device slots (Cat Quest matrices were
     * sticking around under source=amBX and washing the room). Applied only once the
     * frame has validated, so a malformed packet cannot blank the room. */
    const auto drop_previous_owner = [&]() {
        if(!new_owner)
            return;
        for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
            snapshot.devices[i] = DeviceSample{};
        snapshot.has_ambx_aux = false;
        snapshot.has_ambx_waveforms = false;
        snapshot.has_devices = false;
        snapshot.has_frame = false;
        snapshot.semantic_cue = SemanticCueSample{};
    };

    if(frame_type == GameLightingFormat::FrameType::SemanticCue)
    {
        if(size < GameLightingFormat::kSemanticCueHeaderSize)
        {
            stats.packets_error++;
            return false;
        }
        GameLightingFormat::SemanticCueHeader cue_hdr{};
        std::memcpy(&cue_hdr, data, sizeof(cue_hdr));
        if(cue_hdr.active_count > GameLightingFormat::kMaxSemanticCueActives)
        {
            stats.packets_error++;
            return false;
        }
        const std::size_t need = GameLightingFormat::kSemanticCueHeaderSize +
                                 (std::size_t)cue_hdr.active_count * GameLightingFormat::kSemanticCueActiveEntrySize;
        if(size < need)
        {
            stats.packets_error++;
            return false;
        }

        drop_previous_owner();

        SemanticCueSample cue;
        cue.present = true;
        cue.winner_kind = cue_hdr.winner_kind;
        cue.winner_priority = cue_hdr.winner_priority;
        cue.has_wash = (cue_hdr.flags & GameLightingFormat::kSemanticCueFlagHasWash) != 0;
        cue.wash_r = cue_hdr.wash_r;
        cue.wash_g = cue_hdr.wash_g;
        cue.wash_b = cue_hdr.wash_b;
        auto nz = [](const char* p, std::size_t n) -> std::string {
            std::size_t len = 0;
            while(len < n && p[len] != '\0')
                ++len;
            return std::string(p, len);
        };
        cue.game = nz(cue_hdr.game, sizeof(cue_hdr.game));
        cue.winner = nz(cue_hdr.winner, sizeof(cue_hdr.winner));
        cue.actives.reserve(cue_hdr.active_count);
        const GameLightingFormat::SemanticCueActiveEntry* entries =
            reinterpret_cast<const GameLightingFormat::SemanticCueActiveEntry*>(
            data + GameLightingFormat::kSemanticCueHeaderSize);
        for(std::uint8_t i = 0; i < cue_hdr.active_count; ++i)
        {
            SemanticCueSample::Active a;
            a.name = nz(entries[i].name, sizeof(entries[i].name));
            a.kind = entries[i].kind;
            a.priority = entries[i].priority;
            cue.actives.push_back(std::move(a));
        }
        snapshot.semantic_cue = std::move(cue);

        /* Synthesize Keyboard 1×1 wash so Cue destination map / RenderColor keep working. */
        if(snapshot.semantic_cue.has_wash)
        {
            DeviceSample& kb = snapshot.devices[static_cast<std::size_t>(GameLightingFormat::DeviceId::Keyboard)];
            kb.active = true;
            kb.has_grid = true;
            kb.grid_rows = 1;
            kb.grid_cols = 1;
            kb.grid_rgb.fill(0);
            kb.grid_rgb[0] = snapshot.semantic_cue.wash_r;
            kb.grid_rgb[1] = snapshot.semantic_cue.wash_g;
            kb.grid_rgb[2] = snapshot.semantic_cue.wash_b;
            kb.r = snapshot.semantic_cue.wash_r / 255.f;
            kb.g = snapshot.semantic_cue.wash_g / 255.f;
            kb.b = snapshot.semantic_cue.wash_b / 255.f;
            snapshot.has_devices = true;
            snapshot.has_frame = true;
            snapshot.r = kb.r;
            snapshot.g = kb.g;
            snapshot.b = kb.b;
        }
        else if(!snapshot.semantic_cue.winner.empty())
        {
            snapshot.has_frame = true;
        }

        snapshot.sequence = cue_hdr.sequence;
        snapshot.timestamp_ms = cue_hdr.timestamp_ms;
        snapshot.received_ms = NowMs();
        if(!out_source.empty())
            snapshot.source = out_source;
        stats.packets_valid++;
        stats.last_source = out_source.empty() ? snapshot.source : out_source;
        return true;
    }

    if(frame_type == GameLightingFormat::FrameType::AmbxAux)
    {
        if(hdr.rows != 1 || hdr.cols != 9)
        {
            stats.packets_error++;
            return false;
        }
        const std::size_t need = GameLightingFormat::kDeviceGridHeaderSize + 9u * 3u;
        if(size < need)
        {
            stats.packets_error++;
            return false;
        }
        drop_previous_owner();
        const std::uint8_t* rgb = reinterpret_cast<const std::uint8_t*>(data + GameLightingFormat::kDeviceGridHeaderSize);
        for(int i = 0; i < 9; ++i)
        {
            snapshot.ambx_fan[(size_t)i] = rgb[i * 3 + 0] / 255.f;
            snapshot.ambx_rumble[(size_t)i] = rgb[i * 3 + 1] / 255.f;
            snapshot.ambx_rumble_speed[(size_t)i] = rgb[i * 3 + 2] / 255.f;
            snapshot.ambx_rumble_wave[(size_t)i] = 0;
        }
        snapshot.has_ambx_aux = true;
        snapshot.has_ambx_waveforms = false;
        const std::size_t with_waves = need + 9u;
        if(size >= with_waves)
        {
            const std::uint8_t* waves = rgb + 9 * 3;
            for(int i = 0; i < 9; ++i)
                snapshot.ambx_rumble_wave[(size_t)i] = waves[i];
            snapshot.has_ambx_waveforms = true;
        }
        snapshot.received_ms = NowMs();
        if(!out_source.empty())
            snapshot.source = out_source;
        stats.packets_valid++;
        stats.last_source = out_source.empty() ? snapshot.source : out_source;
        return true;
    }

    if(frame_type != GameLightingFormat::FrameType::DeviceGrid)
    {
        stats.packets_error++;
        return false;
    }

    if(hdr.device_id >= GameLightingFormat::kDeviceCount || hdr.rows == 0 || hdr.cols == 0)
    {
        stats.packets_error++;
        return false;
    }
    if(hdr.rows > GameLightingFormat::kMaxGridRows || hdr.cols > GameLightingFormat::kMaxGridCols)
    {
        stats.packets_error++;
        return false;
    }

    const std::size_t cells = (std::size_t)hdr.rows * (std::size_t)hdr.cols;
    const std::size_t need = GameLightingFormat::kDeviceGridHeaderSize + cells * 3u;
    if(size < need || cells > GameLightingFormat::kMaxGridCells)
    {
        stats.packets_error++;
        return false;
    }

    drop_previous_owner();
    DeviceSample& out = snapshot.devices[hdr.device_id];
    /* amBX games send many small steps and time their own fades. */
    const bool blend = out.has_grid && VendorSystemId(out_source) != "ambx";
    const unsigned long long now = NowMs();
    if(blend)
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
            out.blend_ms = gap > kSlowestFrameMs ? kAfterPauseBlendMs : (unsigned int)gap;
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
    std::memcpy(out.grid_rgb.data(), data + GameLightingFormat::kDeviceGridHeaderSize, cells * 3u);

    UpdateAverage(out);

    snapshot.has_frame = true;
    snapshot.has_devices = true;
    snapshot.sequence = hdr.sequence;
    snapshot.timestamp_ms = hdr.timestamp_ms;
    snapshot.received_ms = NowMs();
    if(!out_source.empty())
        snapshot.source = out_source;
    snapshot.r = out.r;
    snapshot.g = out.g;
    snapshot.b = out.b;

    stats.packets_valid++;
    stats.last_source = snapshot.source;
    return true;
}

GameLightingBridge::LightingSnapshot GameLightingBridge::GetSnapshot()
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    /* Return the last ingest as-is. Chroma titles often pause seconds/minutes
     * between SetEffect calls; blanking here made the room go black while the
     * UI still looked "live". Game exit clears via ClearSnapshot (pkt 13). */
    return snapshot;
}

bool GameLightingBridge::BlendFrames(LightingSnapshot& snap, unsigned long long now_ms)
{
    bool running = false;
    for(DeviceSample& sample : snap.devices)
    {
        running |= BlendDevice(sample, now_ms);
    }
    return running;
}

std::uint64_t GameLightingBridge::DataRevision()
{
    return g_lighting_data_revision.load(std::memory_order_relaxed);
}

void GameLightingBridge::GetStats(unsigned int& packets_total,
                                  unsigned int& packets_valid,
                                  unsigned int& packets_error,
                                  std::string& last_source)
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    packets_total = stats.packets_total;
    packets_valid = stats.packets_valid;
    packets_error = stats.packets_error;
    last_source = stats.last_source;
}

unsigned long long GameLightingBridge::SnapshotAgeMs()
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    if(snapshot.received_ms == 0 ||
       (!snapshot.has_frame && !snapshot.has_ambx_aux && !snapshot.has_devices &&
        !snapshot.semantic_cue.present))
        return ~0ull;
    const unsigned long long now = NowMs();
    if(now < snapshot.received_ms)
        return 0;
    return now - snapshot.received_ms;
}

bool GameLightingBridge::IsConnected(unsigned long long stale_ms)
{
    const unsigned long long age = SnapshotAgeMs();
    return age != ~0ull && age <= stale_ms;
}

void GameLightingBridge::ClearSnapshot(const char* ended_by)
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    /* A source that is not driving the room must not blank it when it exits. */
    if(ended_by && ended_by[0] && !snapshot.source.empty() && !EndedSourceMatches(ended_by, snapshot.source))
        return;
    snapshot = LightingSnapshot{};
    /* Do not stuff "exe:end" into last_source — the capture UI treats that as a
     * live game key (and the 24-char wire name already truncates Shipping). */
    stats.last_source.clear();
    g_lighting_data_revision.fetch_add(1, std::memory_order_relaxed);
}

void GameLightingBridge::SetPreferredSystems(const std::map<std::string, std::string>& by_game_key)
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    preferred_systems_ = by_game_key;
}
