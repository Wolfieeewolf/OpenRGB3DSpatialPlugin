// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GAMEWRAPPERSDK_H
#define GAMEWRAPPERSDK_H

/** The game wrappers' packets, from OpenRGB's SDK server. */
namespace GameWrapperSdk
{

/**
 * Takes frames from the wrappers, hands them to their tools, and ends a game.
 * Returns new[] buffer for OpenRGB to free, or nullptr. Sets *size.
 */
unsigned char* HandleSdkCommand(unsigned int pkt_id, const unsigned char* data, unsigned int* size);

} // namespace GameWrapperSdk

#endif
