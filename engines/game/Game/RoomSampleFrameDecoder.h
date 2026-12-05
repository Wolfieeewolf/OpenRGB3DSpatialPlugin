// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef ROOMSAMPLEFRAMEDECODER_H
#define ROOMSAMPLEFRAMEDECODER_H

#include <cstddef>

namespace RoomSampleFrameDecoder
{
/** One Room Ambilight frame from the Minecraft mod, as it arrives through OpenRGB's SDK server
    (FrameHeader + sparse LED texels, RoomSampleFrameProtocol.h). Checks it and hands it to
    GameTelemetryBridge. Any thread (OpenRGB's SDK client threads); frames are applied in order. */
bool Apply(const unsigned char* data, std::size_t size);
}

#endif
