// SPDX-License-Identifier: GPL-2.0-or-later
// Decode SDK / Effect Editor `.amBX_bn` (period-7 XOR with key "ambxsdk").

#ifndef OPENRGB_AMBX_BN_H
#define OPENRGB_AMBX_BN_H

#include <cstddef>
#include <string>
#include <vector>

namespace AmbxBn
{

/** True when `data` looks like an amBX_bn container (magic 04 03 02 01). */
bool LooksLikeBn(const void* data, std::size_t len);

/**
 * Decrypt `.amBX_bn` into concatenated amBX markup text.
 * Returns false on truncated/invalid containers; `out` may still hold partial text.
 */
bool DecodeToMarkup(const void* data, std::size_t len, std::string& out, std::string* error = nullptr);

/** Load a file and decode (binary read). */
bool DecodeFile(const char* path, std::string& out, std::string* error = nullptr);

/**
 * Describe optional binary type=2 trailer after markup chunks.
 * Known: BE type=2 + length-prefixed effect name (e.g. "alert_blue.ambx").
 * The payload after the name is the Effect Editor's project copy of the same
 * effect (objects, assets, fades); the markup alone is the full playable effect.
 */
struct Type2Info
{
    bool present = false;
    std::size_t offset = 0;
    std::size_t size = 0;
    std::string effect_name; /* empty if not parsed */
};

Type2Info InspectType2Trailer(const void* data, std::size_t len);

} // namespace AmbxBn

#endif
