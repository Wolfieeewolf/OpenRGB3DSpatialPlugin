// SPDX-License-Identifier: GPL-2.0-or-later
// Game-frame base light (ambx_framehook.cpp): hooks the game's Present / swap.
#ifndef OPENRGB_AMBX_FRAMEHOOK_H
#define OPENRGB_AMBX_FRAMEHOOK_H

#include <windows.h>

namespace AmbxFrameHook
{
/** From DllMain: reads OPENRGB_AMBX_FXGEN (0 = off). Memory work only. */
void Attach(HMODULE self);
bool Enabled();
/** The game opened amBX: a base light turned on only for lack of it goes off. */
void NoteAmbxOpened();
/** Import slot `dll!fn` (fn null when the module has no name list) holding `cur`:
 *  the hook to put there, or null to leave it. Safe under the loader lock. */
void* ForImport(const char* dll, const char* fn, ULONG_PTR cur);
} // namespace AmbxFrameHook

#endif
