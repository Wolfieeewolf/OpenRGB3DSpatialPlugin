// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef REACTIVEKEYMAP_H
#define REACTIVEKEYMAP_H

#include <cstdint>
#include <string>
#include <vector>

/** Keys and buttons -> the names OpenRGB gives their LEDs ("Key: F"). No logging. */
namespace ReactiveKeyMap
{

/** A key by Windows virtual key and set-1 scan code: its LED's likely names, the likeliest first. */
std::vector<std::string> KeyboardLedNames(unsigned int vk, unsigned int make_code, bool extended, bool pause_prefix);
/** Null-terminated lists; null for a button without one. */
const char* const* MouseAliasNames(unsigned int button);
const char* const* GamepadAliasNames(std::uint16_t xinput_button);

}

#endif
