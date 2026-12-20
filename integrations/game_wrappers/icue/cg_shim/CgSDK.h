// SPDX-License-Identifier: GPL-2.0-or-later
// Corsair CgSDK / Game SDK surface (signatures from public interop + FIDELITY.md).
#pragma once

#include <cstdint>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

enum CorsairAccessMode
{
    CAM_ExclusiveLightingControl = 0
};

enum CorsairError
{
    CE_Success = 0,
    CE_ServerNotFound = 1,
    CE_NoControl = 2,
    CE_ProtocolHandshakeMissing = 3,
    CE_IncompatibleProtocol = 4,
    CE_InvalidArguments = 5,
    CE_SomethingWentWrong = 6,
    CE_MissingPrioritiesFile = 7
};

/* Returned by value on x64 (2× pointer + 2× int + bool ≈ 32 bytes with padding). */
struct CorsairProtocolDetails
{
    const char* sdkVersion;
    const char* serverVersion;
    int sdkProtocolVersion;
    int serverProtocolVersion;
    bool breakingChanges;
};

extern "C" {

__declspec(dllexport) bool CgSdkSetGame(const char* gameName);
__declspec(dllexport) bool CgSdkSetState(const char* stateName);
__declspec(dllexport) bool CgSdkClearState(const char* stateName);
__declspec(dllexport) bool CgSdkClearAllStates(void);
__declspec(dllexport) bool CgSdkSetEvent(const char* eventName);
__declspec(dllexport) bool CgSdkClearAllEvents(void);
__declspec(dllexport) bool CgSdkRequestControl(CorsairAccessMode mode);
__declspec(dllexport) bool CgSdkReleaseControl(CorsairAccessMode mode);
__declspec(dllexport) CorsairError CgSdkGetLastError(void);
__declspec(dllexport) CorsairProtocolDetails CgSdkPerformProtocolHandshake(void);

/* Signatures not published — tee-forward when orig DLL present; else best-effort stubs. */
__declspec(dllexport) bool CgSdkSetStateWithKey(const char* stateName, const char* key);
__declspec(dllexport) bool CgSdkClearStateWithKey(const char* stateName, const char* key);
__declspec(dllexport) bool CgSdkSetEventWithKey(const char* eventName, const char* key);
__declspec(dllexport) bool CgSdkShowProgressBar(const char* name);
__declspec(dllexport) bool CgSdkHideProgressBar(const char* name);
__declspec(dllexport) bool CgSdkSetProgressBarValue(const char* name, float value);

}
