// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperSdk.h"
#include "GameWrapperSdkProtocol.h"
#include "GameLightingBridge.h"
#include "GameLightingFormat.h"

#include <cstring>
#include <vector>

namespace GameWrapperSdk
{
static void AppendDeviceGrid(std::vector<unsigned char>& out,
                             const GameLightingBridge::LightingSnapshot& snap,
                             GameLightingFormat::DeviceId id,
                             const GameLightingBridge::DeviceSample& dev)
{
    if(!dev.has_grid || dev.grid_rows == 0 || dev.grid_cols == 0)
        return;
    const std::size_t cells = (std::size_t)dev.grid_rows * (std::size_t)dev.grid_cols;
    if(cells == 0 || cells > GameLightingFormat::kMaxGridCells)
        return;

    GameLightingFormat::DeviceGridHeader hdr{};
    std::memcpy(hdr.magic, GameLightingFormat::kMagic, 4);
    hdr.sequence = snap.sequence;
    hdr.timestamp_ms = snap.timestamp_ms;
    hdr.frame_type = static_cast<std::uint8_t>(GameLightingFormat::FrameType::DeviceGrid);
    std::memset(hdr.source, 0, sizeof(hdr.source));
    if(!snap.source.empty())
    {
        const std::size_t n = snap.source.size() < sizeof(hdr.source) ? snap.source.size() : sizeof(hdr.source) - 1;
        std::memcpy(hdr.source, snap.source.data(), n);
    }
    hdr.device_id = static_cast<std::uint8_t>(id);
    hdr.rows = dev.grid_rows;
    hdr.cols = dev.grid_cols;
    hdr.flags = GameLightingFormat::kDeviceGridFlagActive;

    const std::size_t rgb_n = cells * 3u;
    const std::size_t off = out.size();
    out.resize(off + sizeof(hdr) + rgb_n);
    std::memcpy(out.data() + off, &hdr, sizeof(hdr));
    std::memcpy(out.data() + off + sizeof(hdr), dev.grid_rgb.data(), rgb_n);
}

static void AppendAmbxAux(std::vector<unsigned char>& out, const GameLightingBridge::LightingSnapshot& snap)
{
    if(!snap.has_ambx_aux)
        return;

    GameLightingFormat::DeviceGridHeader hdr{};
    std::memcpy(hdr.magic, GameLightingFormat::kMagic, 4);
    hdr.sequence = snap.sequence;
    hdr.timestamp_ms = snap.timestamp_ms;
    hdr.frame_type = static_cast<std::uint8_t>(GameLightingFormat::FrameType::AmbxAux);
    std::memset(hdr.source, 0, sizeof(hdr.source));
    if(!snap.source.empty())
    {
        const std::size_t n = snap.source.size() < sizeof(hdr.source) ? snap.source.size() : sizeof(hdr.source) - 1;
        std::memcpy(hdr.source, snap.source.data(), n);
    }
    hdr.device_id = 0;
    hdr.rows = 1;
    hdr.cols = 9;
    hdr.flags = GameLightingFormat::kDeviceGridFlagActive;

    unsigned char rgb[27]{};
    for(int i = 0; i < 9; ++i)
    {
        const float f = snap.ambx_fan[(std::size_t)i];
        const float r = snap.ambx_rumble[(std::size_t)i];
        const float s = snap.ambx_rumble_speed[(std::size_t)i];
        auto to_u8 = [](float v) -> unsigned char {
            if(v <= 0.f)
                return 0;
            if(v >= 1.f)
                return 255;
            return (unsigned char)(v * 255.f + 0.5f);
        };
        rgb[i * 3 + 0] = to_u8(f);
        rgb[i * 3 + 1] = to_u8(r);
        rgb[i * 3 + 2] = to_u8(s);
    }

    const std::size_t body = 27u + (snap.has_ambx_waveforms ? 9u : 0u);
    const std::size_t off = out.size();
    out.resize(off + sizeof(hdr) + body);
    std::memcpy(out.data() + off, &hdr, sizeof(hdr));
    std::memcpy(out.data() + off + sizeof(hdr), rgb, 27);
    if(snap.has_ambx_waveforms)
        std::memcpy(out.data() + off + sizeof(hdr) + 27, snap.ambx_rumble_wave.data(), 9);
}

static void AppendSemanticCue(std::vector<unsigned char>& out, const GameLightingBridge::LightingSnapshot& snap)
{
    if(!snap.semantic_cue.present)
        return;

    const GameLightingBridge::SemanticCueSample& cue = snap.semantic_cue;
    const std::uint8_t count =
        cue.actives.size() > GameLightingFormat::kMaxSemanticCueActives
            ? GameLightingFormat::kMaxSemanticCueActives
            : static_cast<std::uint8_t>(cue.actives.size());

    GameLightingFormat::SemanticCueHeader hdr{};
    std::memcpy(hdr.magic, GameLightingFormat::kMagic, 4);
    hdr.sequence = snap.sequence;
    hdr.timestamp_ms = snap.timestamp_ms;
    hdr.frame_type = static_cast<std::uint8_t>(GameLightingFormat::FrameType::SemanticCue);
    std::memset(hdr.source, 0, sizeof(hdr.source));
    if(!snap.source.empty())
    {
        const std::size_t n = snap.source.size() < sizeof(hdr.source) ? snap.source.size() : sizeof(hdr.source) - 1;
        std::memcpy(hdr.source, snap.source.data(), n);
    }
    hdr.winner_kind = cue.winner_kind;
    hdr.winner_priority = cue.winner_priority;
    hdr.active_count = count;
    hdr.flags = cue.has_wash ? GameLightingFormat::kSemanticCueFlagHasWash : 0;
    if(!cue.game.empty())
    {
        const std::size_t n = cue.game.size() < sizeof(hdr.game) ? cue.game.size() : sizeof(hdr.game) - 1;
        std::memcpy(hdr.game, cue.game.data(), n);
    }
    if(!cue.winner.empty())
    {
        const std::size_t n = cue.winner.size() < sizeof(hdr.winner) ? cue.winner.size() : sizeof(hdr.winner) - 1;
        std::memcpy(hdr.winner, cue.winner.data(), n);
    }
    hdr.wash_r = cue.wash_r;
    hdr.wash_g = cue.wash_g;
    hdr.wash_b = cue.wash_b;

    const std::size_t body = (std::size_t)count * sizeof(GameLightingFormat::SemanticCueActiveEntry);
    const std::size_t off = out.size();
    out.resize(off + sizeof(hdr) + body);
    std::memcpy(out.data() + off, &hdr, sizeof(hdr));
    GameLightingFormat::SemanticCueActiveEntry* entries =
        reinterpret_cast<GameLightingFormat::SemanticCueActiveEntry*>(out.data() + off + sizeof(hdr));
    std::memset(entries, 0, body);
    for(std::uint8_t i = 0; i < count; ++i)
    {
        const GameLightingBridge::SemanticCueSample::Active& a = cue.actives[(std::size_t)i];
        if(!a.name.empty())
        {
            const std::size_t n = a.name.size() < sizeof(entries[i].name) ? a.name.size() : sizeof(entries[i].name) - 1;
            std::memcpy(entries[i].name, a.name.data(), n);
        }
        entries[i].kind = a.kind;
        entries[i].priority = a.priority;
    }
}

/** Exact byte length of one GW01 datagram at `p`, or 0 if truncated / unknown. */
static std::size_t Gw01FrameByteSize(const unsigned char* p, std::size_t avail)
{
    if(!p || avail < GameLightingFormat::kDeviceGridHeaderSize)
        return 0;
    if(!GameLightingFormat::IsMagic(reinterpret_cast<const char*>(p), avail))
        return 0;

    GameLightingFormat::DeviceGridHeader hdr{};
    std::memcpy(&hdr, p, sizeof(hdr));
    const GameLightingFormat::FrameType ft = static_cast<GameLightingFormat::FrameType>(hdr.frame_type);

    if(ft == GameLightingFormat::FrameType::AmbxAux)
    {
        const std::size_t base = GameLightingFormat::kDeviceGridHeaderSize + 27u;
        if(avail < base)
            return 0;
        const std::size_t rem = avail - base;
        if(rem == 0)
            return base;
        if(rem >= 4 && GameLightingFormat::IsMagic(reinterpret_cast<const char*>(p + base), rem))
            return base;
        if(rem < 9)
            return 0;
        const std::size_t with = base + 9u;
        if(avail == with)
            return with;
        if(avail >= with + 4 &&
           GameLightingFormat::IsMagic(reinterpret_cast<const char*>(p + with), avail - with))
            return with;
        return with;
    }

    if(ft == GameLightingFormat::FrameType::SemanticCue)
    {
        if(avail < GameLightingFormat::kSemanticCueHeaderSize)
            return 0;
        GameLightingFormat::SemanticCueHeader cue{};
        std::memcpy(&cue, p, sizeof(cue));
        if(cue.active_count > GameLightingFormat::kMaxSemanticCueActives)
            return 0;
        const std::size_t need = GameLightingFormat::kSemanticCueHeaderSize +
                                 (std::size_t)cue.active_count * GameLightingFormat::kSemanticCueActiveEntrySize;
        return (avail >= need) ? need : 0;
    }

    if(ft != GameLightingFormat::FrameType::DeviceGrid)
        return 0;
    if(hdr.rows == 0 || hdr.cols == 0)
        return 0;
    if(hdr.rows > GameLightingFormat::kMaxGridRows || hdr.cols > GameLightingFormat::kMaxGridCols)
        return 0;
    const std::size_t cells = (std::size_t)hdr.rows * (std::size_t)hdr.cols;
    if(cells > GameLightingFormat::kMaxGridCells)
        return 0;
    const std::size_t need = GameLightingFormat::kDeviceGridHeaderSize + cells * 3u;
    return (avail >= need) ? need : 0;
}

static unsigned char* HandlePushFrame(const unsigned char* data, unsigned int* size)
{
    GameWrapperSdkProtocol::GwPushFrameReply reply{};
    reply.status = GameWrapperSdkProtocol::kSdkGwPushOk;
    reply.frames_accepted = 0;

    if(!data || !size || *size == 0)
    {
        reply.status = GameWrapperSdkProtocol::kSdkGwPushBadMagic;
        unsigned char* out = new unsigned char[sizeof(reply)];
        std::memcpy(out, &reply, sizeof(reply));
        if(size)
            *size = (unsigned int)sizeof(reply);
        return out;
    }

    std::size_t off = 0;
    const std::size_t total = *size;
    bool saw_any = false;
    bool saw_bad = false;

    while(off < total)
    {
        while(off < total &&
              !GameLightingFormat::IsMagic(reinterpret_cast<const char*>(data + off), total - off))
            ++off;
        if(off >= total)
            break;

        const std::size_t frame_n = Gw01FrameByteSize(data + off, total - off);
        if(frame_n == 0)
        {
            saw_bad = true;
            break;
        }

        saw_any = true;
        if(GameLightingBridge::IngestFrame(reinterpret_cast<const char*>(data + off), frame_n))
            ++reply.frames_accepted;
        else
            saw_bad = true;
        off += frame_n;
    }

    if(!saw_any)
        reply.status = GameWrapperSdkProtocol::kSdkGwPushBadMagic;
    else if(saw_bad)
        reply.status = GameWrapperSdkProtocol::kSdkGwPushParseError;

    unsigned char* out = new unsigned char[sizeof(reply)];
    std::memcpy(out, &reply, sizeof(reply));
    *size = (unsigned int)sizeof(reply);
    return out;
}

static unsigned char* HandleGetFrame(const unsigned char* data, unsigned int* size)
{
    std::uint32_t known = 0;
    if(data && size && *size >= sizeof(known))
        std::memcpy(&known, data, sizeof(known));

    const std::uint64_t rev = GameLightingBridge::DataRevision();
    const GameLightingBridge::LightingSnapshot snap = GameLightingBridge::GetSnapshot();
    const unsigned long long age = GameLightingBridge::SnapshotAgeMs();

    GameWrapperSdkProtocol::GwGetFrameReplyHeader hdr{};
    hdr.revision = (std::uint32_t)(rev & 0xFFFFFFFFu);
    hdr.age_ms = (std::uint32_t)(age > 0xFFFFFFFFull ? 0xFFFFFFFFu : age);
    hdr.sequence = snap.sequence;
    std::memset(hdr.source, 0, sizeof(hdr.source));
    if(!snap.source.empty())
    {
        const std::size_t n = snap.source.size() < sizeof(hdr.source) ? snap.source.size() : sizeof(hdr.source) - 1;
        std::memcpy(hdr.source, snap.source.data(), n);
    }

    if(!snap.has_frame && !snap.has_devices && !snap.has_ambx_aux && !snap.semantic_cue.present)
    {
        hdr.status = GameWrapperSdkProtocol::kSdkGwEmpty;
        hdr.frame_count = 0;
        unsigned char* reply = new unsigned char[sizeof(hdr)];
        std::memcpy(reply, &hdr, sizeof(hdr));
        if(size)
            *size = (unsigned int)sizeof(hdr);
        return reply;
    }

    if(known != 0 && known == hdr.revision)
    {
        hdr.status = GameWrapperSdkProtocol::kSdkGwUnchanged;
        hdr.frame_count = 0;
        unsigned char* reply = new unsigned char[sizeof(hdr)];
        std::memcpy(reply, &hdr, sizeof(hdr));
        if(size)
            *size = (unsigned int)sizeof(hdr);
        return reply;
    }

    std::vector<unsigned char> frames;
    frames.reserve(4096);
    std::uint32_t count = 0;
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        const GameLightingFormat::DeviceId id = static_cast<GameLightingFormat::DeviceId>(i);
        const GameLightingBridge::DeviceSample& dev = snap.devices[(std::size_t)i];
        if(!dev.active && !dev.has_grid)
            continue;
        const std::size_t before = frames.size();
        AppendDeviceGrid(frames, snap, id, dev);
        if(frames.size() > before)
            ++count;
    }
    {
        const std::size_t before = frames.size();
        AppendAmbxAux(frames, snap);
        if(frames.size() > before)
            ++count;
    }
    {
        const std::size_t before = frames.size();
        AppendSemanticCue(frames, snap);
        if(frames.size() > before)
            ++count;
    }

    if(count == 0)
    {
        hdr.status = GameWrapperSdkProtocol::kSdkGwEmpty;
        hdr.frame_count = 0;
        unsigned char* reply = new unsigned char[sizeof(hdr)];
        std::memcpy(reply, &hdr, sizeof(hdr));
        if(size)
            *size = (unsigned int)sizeof(hdr);
        return reply;
    }

    hdr.status = GameWrapperSdkProtocol::kSdkGwFrame;
    hdr.frame_count = count;
    const std::size_t total = sizeof(hdr) + frames.size();
    unsigned char* reply = new unsigned char[total];
    std::memcpy(reply, &hdr, sizeof(hdr));
    if(!frames.empty())
        std::memcpy(reply + sizeof(hdr), frames.data(), frames.size());
    if(size)
        *size = (unsigned int)total;
    return reply;
}

unsigned char* HandleEndSession(const unsigned char* data, unsigned int* size)
{
    char src[25]{};
    if(data && size && *size >= sizeof(GameWrapperSdkProtocol::GwEndSessionRequest))
    {
        GameWrapperSdkProtocol::GwEndSessionRequest req{};
        std::memcpy(&req, data, sizeof(req));
        std::memcpy(src, req.source, sizeof(req.source));
        src[24] = '\0';
    }
    GameLightingBridge::ClearSnapshot(src[0] ? src : nullptr);

    GameWrapperSdkProtocol::GwEndSessionReply reply{};
    reply.status = 0;
    unsigned char* out = new unsigned char[sizeof(reply)];
    std::memcpy(out, &reply, sizeof(reply));
    if(size)
        *size = (unsigned int)sizeof(reply);
    return out;
}

unsigned char* HandleSdkCommand(unsigned int pkt_id, const unsigned char* data, unsigned int* size)
{
    if(pkt_id == GameWrapperSdkProtocol::kSdkGwPushFrame)
        return HandlePushFrame(data, size);
    if(pkt_id == GameWrapperSdkProtocol::kSdkGwGetFrame)
        return HandleGetFrame(data, size);
    if(pkt_id == GameWrapperSdkProtocol::kSdkGwEndSession)
        return HandleEndSession(data, size);
    return nullptr;
}

} // namespace GameWrapperSdk
