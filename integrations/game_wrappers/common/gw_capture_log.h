// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>
#include <cstddef>

/* Capture log. OPENRGB_GW_CAPTURE: 0/off | 1/full (default) | sampled (~10 Hz). */
namespace GwCapture
{

void BeginSession();
void EndSession();

void LogApi(const char* api, const char* detail);
/* Never sampled: for rare, one-off facts (setup queries, first use of a light). */
void LogApiAlways(const char* api, const char* detail);
void LogUnhandled(const char* api, int effect, const char* detail);
void LogParamDump(const char* api, int effect, const void* data, std::size_t bytes);

void LogStatic(const char* device, int effect, std::uint32_t color);
void LogStaticDual(const char* device, int effect, std::uint32_t c1, std::uint32_t c2);
void LogGrid(const char* device,
             int effect,
             const std::uint32_t* colors,
             int rows,
             int cols);

void NoteCreate(const char* device, int effect, bool stored);
void NoteSetEffect(const char* device, bool found);
void NoteDeleteEffect();

const char* SessionPath();

} // namespace GwCapture
