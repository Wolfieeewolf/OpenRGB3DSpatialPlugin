// SPDX-License-Identifier: GPL-2.0-or-later

#include "PlayerEngines.h"

void RegisterPlayerEngines()
{
    RegisterScreenMirrorEngine();
    RegisterMovieSyncEngine();
    RegisterShaderFieldEffects();
    RegisterFolderVolumeEffects();
    RegisterMinecraftEffects();
    RegisterGameWrapperEngine();
}
