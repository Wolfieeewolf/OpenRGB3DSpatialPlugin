// SPDX-License-Identifier: GPL-2.0-or-later
// Codemasters JPAK reader (Race Driver 3 ambience.jpk) — plaintext .ambx/.retr blobs.

#ifndef OPENRGB_AMBX_JPAK_H
#define OPENRGB_AMBX_JPAK_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace AmbxJpak
{

struct Entry
{
    std::string name; /* e.g. seq_06.ambx */
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
};

/** Parse an in-memory JPAK. Returns false on bad magic / truncated directory. */
bool Parse(const void* data, std::size_t len, std::vector<Entry>& out, std::string* error = nullptr);

/** Load file from disk into memory then Parse. */
bool LoadFile(const char* path, std::vector<std::uint8_t>& file, std::vector<Entry>& entries,
              std::string* error = nullptr);

/**
 * Resolve a script/event key to an .ambx blob.
 * Accepts "seq_06", "SEQ_06", "seq_06.ambx", "menu", etc. Prefers .ambx over .retr.
 */
bool FindAmbx(const std::vector<Entry>& entries, const std::vector<std::uint8_t>& file, const char* key,
              std::string& out_markup, std::string* matched_name = nullptr);

/** Lowercase ASCII helper. */
std::string Lower(std::string s);

} // namespace AmbxJpak

#endif
