// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperSdk.h"
#include "GameWrapperSdkProtocol.h"
#include "GameLightingBridge.h"
#include "GameLightingFormat.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace GameWrapperSdk
{

/** Text into a fixed-size field, cut to fit and always ending in a zero. */
template<std::size_t N> static void SetField(char (&field)[N], const std::string& text)
{
    std::memset(field, 0, N);
    std::memcpy(field, text.data(), std::min(text.size(), N - 1));
}

template<class T> static void Append(std::vector<unsigned char>& out, const T& part)
{
    const unsigned char* const bytes = reinterpret_cast<const unsigned char*>(&part);
    out.insert(out.end(), bytes, bytes + sizeof(part));
}

/** A reply as OpenRGB wants it: it sends and frees it. */
template<class T>
static unsigned char* Reply(const T& head, unsigned int* size, const std::vector<unsigned char>& body = {})
{
    unsigned char* const reply = new unsigned char[sizeof(head) + body.size()];
    std::memcpy(reply, &head, sizeof(head));
    std::copy(body.begin(), body.end(), reply + sizeof(head));
    if(size)
    {
        *size = (unsigned int)(sizeof(head) + body.size());
    }
    return reply;
}

/** What every GW01 frame starts with. */
template<class Header>
static Header MakeHeader(const GameLightingBridge::LightingSnapshot& snap, GameLightingFormat::FrameType type)
{
    Header hdr{};
    std::memcpy(hdr.magic, GameLightingFormat::kMagic, sizeof(hdr.magic));
    hdr.sequence = snap.sequence;
    hdr.timestamp_ms = snap.timestamp_ms;
    hdr.frame_type = (std::uint8_t)type;
    SetField(hdr.source, snap.source);
    return hdr;
}

static void AppendDeviceGrid(std::vector<unsigned char>& out, const GameLightingBridge::LightingSnapshot& snap,
                             std::uint8_t device_id)
{
    const GameLightingBridge::DeviceSample& device = snap.devices[device_id];
    GameLightingFormat::DeviceGridHeader hdr =
        MakeHeader<GameLightingFormat::DeviceGridHeader>(snap, GameLightingFormat::FrameType::DeviceGrid);
    hdr.device_id = device_id;
    hdr.rows = device.grid_rows;
    hdr.cols = device.grid_cols;
    hdr.flags = GameLightingFormat::kDeviceGridFlagActive;
    Append(out, hdr);
    out.insert(out.end(), device.grid_rgb.begin(),
               device.grid_rgb.begin() + (std::ptrdiff_t)device.grid_rows * device.grid_cols * 3);
}

static unsigned char ToByte(float v)
{
    return (unsigned char)std::lround(std::clamp(v, 0.f, 1.f) * 255.f);
}

static void AppendAmbxAux(std::vector<unsigned char>& out, const GameLightingBridge::LightingSnapshot& snap)
{
    GameLightingFormat::DeviceGridHeader hdr =
        MakeHeader<GameLightingFormat::DeviceGridHeader>(snap, GameLightingFormat::FrameType::AmbxAux);
    hdr.rows = 1;
    hdr.cols = 9;
    hdr.flags = GameLightingFormat::kDeviceGridFlagActive;
    Append(out, hdr);
    for(std::size_t i = 0; i < 9; ++i)
    {
        out.push_back(ToByte(snap.ambx_fan[i]));
        out.push_back(ToByte(snap.ambx_rumble[i]));
        out.push_back(ToByte(snap.ambx_rumble_speed[i]));
    }
    if(snap.has_ambx_waveforms)
    {
        out.insert(out.end(), snap.ambx_rumble_wave.begin(), snap.ambx_rumble_wave.end());
    }
}

static void AppendSemanticCue(std::vector<unsigned char>& out, const GameLightingBridge::LightingSnapshot& snap)
{
    const GameLightingBridge::SemanticCueSample& cue = snap.semantic_cue;
    GameLightingFormat::SemanticCueHeader hdr =
        MakeHeader<GameLightingFormat::SemanticCueHeader>(snap, GameLightingFormat::FrameType::SemanticCue);
    hdr.winner_kind = cue.winner_kind;
    hdr.winner_priority = cue.winner_priority;
    hdr.active_count = (std::uint8_t)cue.actives.size(); /* never more than came in: kMaxSemanticCueActives */
    hdr.flags = cue.has_wash ? GameLightingFormat::kSemanticCueFlagHasWash : (std::uint8_t)0;
    SetField(hdr.game, cue.game);
    SetField(hdr.winner, cue.winner);
    hdr.wash_r = cue.wash_r;
    hdr.wash_g = cue.wash_g;
    hdr.wash_b = cue.wash_b;
    Append(out, hdr);
    for(const GameLightingBridge::SemanticCueSample::Active& active : cue.actives)
    {
        GameLightingFormat::SemanticCueActiveEntry entry{};
        SetField(entry.name, active.name);
        entry.kind = active.kind;
        entry.priority = active.priority;
        Append(out, entry);
    }
}

static unsigned char* HandlePushFrame(const unsigned char* data, unsigned int* size)
{
    const char* const bytes = reinterpret_cast<const char*>(data);
    const std::size_t total = data && size ? *size : 0;
    GameWrapperSdkProtocol::GwPushFrameReply reply{};
    reply.status = GameWrapperSdkProtocol::kSdkGwPushBadMagic; /* until there is a frame */
    std::size_t at = 0;
    while(at < total)
    {
        if(!GameLightingFormat::IsMagic(bytes + at, total - at))
        {
            ++at;
            continue;
        }
        const std::size_t frame = GameLightingFormat::FrameSize(bytes + at, total - at);
        if(!GameLightingBridge::IngestFrame(bytes + at, total - at))
        {
            reply.status = GameWrapperSdkProtocol::kSdkGwPushParseError;
            break;
        }
        reply.status = GameWrapperSdkProtocol::kSdkGwPushOk;
        ++reply.frames_accepted;
        at += frame;
    }
    return Reply(reply, size);
}

static unsigned char* HandleGetFrame(const unsigned char* data, unsigned int* size)
{
    GameWrapperSdkProtocol::GwGetFrameRequest request{};
    if(data && size && *size >= sizeof(request))
    {
        std::memcpy(&request, data, sizeof(request));
    }

    const std::uint32_t revision = (std::uint32_t)GameLightingBridge::DataRevision();
    const unsigned long long age = GameLightingBridge::SnapshotAgeMs();
    const GameLightingBridge::LightingSnapshot snap = GameLightingBridge::GetSnapshot();
    GameWrapperSdkProtocol::GwGetFrameReplyHeader hdr{};
    hdr.status = GameWrapperSdkProtocol::kSdkGwEmpty;
    hdr.revision = revision;
    hdr.age_ms = (std::uint32_t)std::min<unsigned long long>(age, 0xFFFFFFFFull);
    hdr.sequence = snap.sequence;
    SetField(hdr.source, snap.source);
    if(snap.HasContent() && request.known_revision != 0 && request.known_revision == revision)
    {
        hdr.status = GameWrapperSdkProtocol::kSdkGwUnchanged;
        return Reply(hdr, size);
    }

    std::vector<unsigned char> frames;
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        if(snap.devices[i].has_grid)
        {
            AppendDeviceGrid(frames, snap, i);
            ++hdr.frame_count;
        }
    }
    if(snap.has_ambx_aux)
    {
        AppendAmbxAux(frames, snap);
        ++hdr.frame_count;
    }
    if(snap.semantic_cue.present)
    {
        AppendSemanticCue(frames, snap);
        ++hdr.frame_count;
    }
    if(hdr.frame_count > 0)
    {
        hdr.status = GameWrapperSdkProtocol::kSdkGwFrame;
    }
    return Reply(hdr, size, frames);
}

static unsigned char* HandleEndSession(const unsigned char* data, unsigned int* size)
{
    std::string source;
    if(data && size && *size >= sizeof(GameWrapperSdkProtocol::GwEndSessionRequest))
    {
        GameWrapperSdkProtocol::GwEndSessionRequest request{};
        std::memcpy(&request, data, sizeof(request));
        source.assign(request.source, std::find(request.source, request.source + sizeof(request.source), '\0'));
    }
    GameLightingBridge::ClearSnapshot(source);
    return Reply(GameWrapperSdkProtocol::GwEndSessionReply{}, size);
}

unsigned char* HandleSdkCommand(unsigned int pkt_id, const unsigned char* data, unsigned int* size)
{
    switch(pkt_id)
    {
        case GameWrapperSdkProtocol::kSdkGwPushFrame:
            return HandlePushFrame(data, size);
        case GameWrapperSdkProtocol::kSdkGwGetFrame:
            return HandleGetFrame(data, size);
        case GameWrapperSdkProtocol::kSdkGwEndSession:
            return HandleEndSession(data, size);
        default:
            return nullptr;
    }
}

} // namespace GameWrapperSdk
