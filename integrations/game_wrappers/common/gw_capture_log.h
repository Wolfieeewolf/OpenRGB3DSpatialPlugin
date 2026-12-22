// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>
#include <cstddef>

/* Capture log, in the dev copy of the wrappers only (GW_DEV_LOG, build_shims.ps1 -Dev).
 * The copy users get has no log code in it: these macros leave nothing behind, not
 * even their arguments. Never call GwCapture directly, and put code that only feeds
 * the log inside #ifdef GW_DEV_LOG.
 *   GW_CAPTURE(LogGrid(...));
 *   GW_LOG("tag", "format %d", n);   GW_LOG_ALWAYS(...) is never sampled */
/* Debug switches (OPENRGB_* environment variables) are read by dev copies only. */
#ifdef GW_DEV_LOG
#define GW_DEV_ENV(name, buf, size) GetEnvironmentVariableA(name, buf, size)
#else
#define GW_DEV_ENV(name, buf, size) ((void)(buf), 0ul)
#endif

#ifndef GW_DEV_LOG
#define GW_CAPTURE(...) ((void)0)
#define GW_LOG(...) ((void)0)
#define GW_LOG_ALWAYS(...) ((void)0)
#else
#define GW_CAPTURE(...) GwCapture::__VA_ARGS__
#define GW_LOG(...) GwCapture::Logf(false, __VA_ARGS__)
#define GW_LOG_ALWAYS(...) GwCapture::Logf(true, __VA_ARGS__)

/* In a dev copy, OPENRGB_GW_CAPTURE: 0/off | 1/full (default) | sampled (~10 Hz). */
namespace GwCapture
{

void BeginSession();
void EndSession();

void LogApi(const char* api, const char* detail);
/* Never sampled: for rare, one-off facts (setup queries, first use of a light). */
void LogApiAlways(const char* api, const char* detail);
void Logf(bool always, const char* api, const char* fmt, ...);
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
#endif // GW_DEV_LOG
