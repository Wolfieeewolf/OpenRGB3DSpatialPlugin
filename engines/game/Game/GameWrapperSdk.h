// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GAMEWRAPPERSDK_H
#define GAMEWRAPPERSDK_H

/** OpenRGB SDK handlers for live GW01 snapshot tap (capture tools). */
namespace GameWrapperSdk
{

/**
 * Handle plugin-specific SDK packets for game-wrapper capture.
 * Returns new[] buffer for OpenRGB to free, or nullptr. Sets *size.
 */
unsigned char* HandleSdkCommand(unsigned int pkt_id, const unsigned char* data, unsigned int* size);

} // namespace GameWrapperSdk

#endif
