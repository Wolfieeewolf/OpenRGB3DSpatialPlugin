// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef PLAYER_ENGINES_H
#define PLAYER_ENGINES_H

/** Puts every effect in the list, the look files' too. Call once from Load(). */
void RegisterPlayerEngines();

void RegisterReactiveEngine();
void RegisterScreenMirrorEngine();
void RegisterMovieSyncEngine();
void RegisterShaderFieldEffects();
void RegisterFolderVolumeEffects();
void RegisterMinecraftEffects();
void RegisterGameWrapperEngine();

#endif
