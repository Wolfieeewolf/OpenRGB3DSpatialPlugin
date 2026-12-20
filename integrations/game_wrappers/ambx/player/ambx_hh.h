// SPDX-License-Identifier: GPL-2.0-or-later
// Hell's Highway .ambx/.retr keystream decode (table from user's biahh.exe).

#ifndef OPENRGB_AMBX_HH_H
#define OPENRGB_AMBX_HH_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace AmbxHh
{

constexpr std::size_t kTableLen = 274;

/** True when bytes look like HH-scrambled markup (not plain <ambx, not bn magic). */
bool LooksScrambled(const void* data, std::size_t len);

/** Load 274 LE u32s from biahh.exe (.data). Tries OPENRGB_AMBX_BIAHH then common Steam paths. */
bool LoadKeytableFromExe(const char* exe_path, std::vector<std::uint32_t>& table, std::string* error = nullptr);

/** Find biahh.exe via env OPENRGB_AMBX_BIAHH or a short Steam library probe. */
bool FindBiahhExe(std::string& out_path);

/** Decode in place using table (alphabet = tab + 0x20..0x7D). */
bool Decode(const void* data, std::size_t len, const std::vector<std::uint32_t>& table, std::string& out);

/**
 * If data is scrambled HH and a keytable can be loaded, decode to markup.
 * If already markup / bn / empty, returns false without error (caller tries other paths).
 */
bool TryDecodeToMarkup(const void* data, std::size_t len, std::string& out, std::string* error = nullptr);

} // namespace AmbxHh

#endif
