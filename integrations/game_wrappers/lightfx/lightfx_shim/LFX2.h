// SPDX-License-Identifier: GPL-2.0-or-later
// Dell LightFX 2.0 export declarations.
// API names and values restate the vendor SDK so games can load this DLL; checked against
// Aurora-RGB/Aurora-Wrappers (MIT, Copyright (c) 2016 Anton Pupkov). See THIRD-PARTY-NOTICES.md.
#pragma once

#include "LFXDecl.h"

/* Dell's header: STDCALL only when _STDCALL_SUPPORTED, otherwise cdecl.
 * Shipping LightFX.dll exports are cdecl; a stdcall mismatch would corrupt the
 * stack in 32-bit games. */
#ifndef STDCALL
#ifdef _STDCALL_SUPPORTED
#define STDCALL __stdcall
#else
#define STDCALL
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

__declspec(dllexport) LFX_RESULT STDCALL LFX_Initialize();
__declspec(dllexport) LFX_RESULT STDCALL LFX_Release();
__declspec(dllexport) LFX_RESULT STDCALL LFX_Reset();
__declspec(dllexport) LFX_RESULT STDCALL LFX_Update();
__declspec(dllexport) LFX_RESULT STDCALL LFX_UpdateDefault();
__declspec(dllexport) LFX_RESULT STDCALL LFX_GetNumDevices(unsigned int* const numDevices);
__declspec(dllexport) LFX_RESULT STDCALL LFX_GetDeviceDescription(const unsigned int index,
                                                                  char* const description,
                                                                  const unsigned int descriptionSize,
                                                                  unsigned char* const deviceType);
__declspec(dllexport) LFX_RESULT STDCALL LFX_GetNumLights(const unsigned int deviceIndex,
                                                         unsigned int* const numLights);
__declspec(dllexport) LFX_RESULT STDCALL LFX_GetLightDescription(const unsigned int deviceIndex,
                                                                const unsigned int lightIndex,
                                                                char* const description,
                                                                const unsigned int descriptionSize);
__declspec(dllexport) LFX_RESULT STDCALL LFX_GetLightLocation(const unsigned int deviceIndex,
                                                             const unsigned int lightIndex,
                                                             PLFX_POSITION const location);
__declspec(dllexport) LFX_RESULT STDCALL LFX_GetLightColor(const unsigned int deviceIndex,
                                                          const unsigned int lightIndex,
                                                          PLFX_COLOR const color);
__declspec(dllexport) LFX_RESULT STDCALL LFX_SetLightColor(const unsigned int deviceIndex,
                                                          const unsigned int lightIndex,
                                                          const PLFX_COLOR color);
__declspec(dllexport) LFX_RESULT STDCALL LFX_Light(const unsigned int locationMask,
                                                  const unsigned int packedColor);
__declspec(dllexport) LFX_RESULT STDCALL LFX_SetLightActionColor(const unsigned int deviceIndex,
                                                                const unsigned int lightIndex,
                                                                const unsigned int actionType,
                                                                const PLFX_COLOR color);
__declspec(dllexport) LFX_RESULT STDCALL LFX_SetLightActionColorEx(const unsigned int deviceIndex,
                                                                  const unsigned int lightIndex,
                                                                  const unsigned int actionType,
                                                                  const PLFX_COLOR primary,
                                                                  const PLFX_COLOR secondary);
__declspec(dllexport) LFX_RESULT STDCALL LFX_ActionColor(const unsigned int locationMask,
                                                        const unsigned int actionType,
                                                        const unsigned int packedColor);
__declspec(dllexport) LFX_RESULT STDCALL LFX_ActionColorEx(const unsigned int locationMask,
                                                          const unsigned int actionType,
                                                          const unsigned int packedPrimary,
                                                          const unsigned int packedSecondary);
__declspec(dllexport) LFX_RESULT STDCALL LFX_SetTiming(const int timing);
__declspec(dllexport) LFX_RESULT STDCALL LFX_GetVersion(char* const version, const unsigned int versionSize);

#ifdef __cplusplus
}
#endif

#define LFX_DLL_NAME "LightFX.dll"
