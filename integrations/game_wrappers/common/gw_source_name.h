// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

/* GW01 source[24]: "prefix" + host exe basename (hash-truncated if too long). */
namespace GwSource
{

constexpr unsigned kSourceBytes = 24;

/** Write a NUL-terminated tag into out[24]. prefix e.g. "logi:" / "lfx:" / "". */
void FromHostExe(char out[kSourceBytes], const char* prefix);

} // namespace GwSource
