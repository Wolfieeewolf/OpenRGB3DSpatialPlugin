// SPDX-License-Identifier: GPL-2.0-or-later
//
// OpenRGB SDK plugin-specific packets for live game-wrapper (GW01) capture.
// Push (12) / poll (11) over ORGB :6742.

#ifndef GAMEWRAPPERSDKPROTOCOL_H
#define GAMEWRAPPERSDKPROTOCOL_H

#include "GameLightingFormat.h"

#include <cstdint>

namespace GameWrapperSdkProtocol
{

/**
 * Plugin-specific pkt_id values (first u32 of NET_PACKET_ID_PLUGINMANAGER_PLUGIN_SPECIFIC
 * payload). Shares the id space with RoomSampleFrameProtocol / MovieSync.
 *
 * 1–3  room / telemetry
 * 10   Movie Sync
 * 11   GW frame poll (this file)
 * 12   GW frame push (this file)
 * 13   GW end session / clear snapshot (this file)
 */
constexpr std::uint32_t kSdkGwGetFrame = 11;
constexpr std::uint32_t kSdkGwPushFrame = 12;
constexpr std::uint32_t kSdkGwEndSession = 13;

/** Reply status for kSdkGwGetFrame. */
constexpr std::uint32_t kSdkGwEmpty = 0;      /* no wrapper frames yet */
constexpr std::uint32_t kSdkGwUnchanged = 1;  /* client known_revision is current */
constexpr std::uint32_t kSdkGwFrame = 2;      /* envelope + GW01 datagrams follow */

/** Reply status for kSdkGwPushFrame. */
constexpr std::uint32_t kSdkGwPushOk = 0;
constexpr std::uint32_t kSdkGwPushBadMagic = 1;
constexpr std::uint32_t kSdkGwPushParseError = 2;

#pragma pack(push, 1)

/** Request body (optional). Missing / short → treat known_revision as 0. */
struct GwGetFrameRequest
{
    std::uint32_t known_revision; /**< 0 = always send when data exists */
};

/**
 * Reply when status == kSdkGwFrame:
 *   GwGetFrameReplyHeader
 *   then frame_count × raw GW01 datagrams (DeviceGrid and/or AmbxAux),
 *   each starting with magic 'GW01' (same layout as UDP).
 */
struct GwGetFrameReplyHeader
{
    std::uint32_t status;   /**< kSdkGwEmpty / Unchanged / Frame */
    std::uint32_t revision; /**< GameLightingBridge::DataRevision() */
    std::uint32_t age_ms;   /**< SnapshotAgeMs() */
    std::uint32_t sequence; /**< last GW01 sequence */
    std::uint32_t frame_count;
    char source[24];
};

/**
 * Push request body: concatenated raw GW01 datagrams (DeviceGrid and/or AmbxAux).
 * No envelope — walk magic 'GW01' + header sizes.
 */
struct GwPushFrameReply
{
    std::uint32_t status;         /**< kSdkGwPushOk / BadMagic / ParseError */
    std::uint32_t frames_accepted;
};

/** Request body for kSdkGwEndSession (optional; missing → empty source). */
struct GwEndSessionRequest
{
    char source[24]; /**< who ended the session (exe / session_watch) */
};

struct GwEndSessionReply
{
    std::uint32_t status; /**< 0 = cleared */
};

#pragma pack(pop)

static_assert(sizeof(GwGetFrameRequest) == 4, "GwGetFrameRequest");
static_assert(sizeof(GwGetFrameReplyHeader) == 44, "GwGetFrameReplyHeader");
static_assert(sizeof(GwPushFrameReply) == 8, "GwPushFrameReply");
static_assert(sizeof(GwEndSessionRequest) == 24, "GwEndSessionRequest");
static_assert(sizeof(GwEndSessionReply) == 4, "GwEndSessionReply");

} // namespace GameWrapperSdkProtocol

#endif
