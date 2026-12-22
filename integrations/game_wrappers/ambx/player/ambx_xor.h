// SPDX-License-Identifier: GPL-2.0-or-later
// OneShotMediaPlayer / amBX Viewer CHAPTER1.AMBX: repeating XOR with key "amBX"
// (see amBX_Demo-* ScriptLoader @ 0x412850).

#ifndef OPENRGB_AMBX_XOR_H
#define OPENRGB_AMBX_XOR_H

#include <cstddef>
#include <string>

namespace AmbxXor
{

/** True when XOR with "amBX" yields markup starting with "<am". */
bool LooksLikeViewerScript(const void* data, std::size_t len);

/** Decode Viewer CHAPTER1 (or any buffer) with repeating key "amBX". */
bool DecodeToMarkup(const void* data, std::size_t len, std::string& out);

} // namespace AmbxXor

#endif
