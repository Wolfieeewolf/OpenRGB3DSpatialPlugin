// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef JSONFILE_H
#define JSONFILE_H

#include "filesystem.h"

#include <nlohmann/json.hpp>

#include <string>

namespace JsonFile
{
/** Read a whole JSON file, comments allowed. When it can't be read `out` stays as it was, and the reason
 *  goes to `error`. */
bool Read(const filesystem::path& path, nlohmann::json* out, std::string* error = nullptr);

/** Write it, and its folder when that isn't there yet. The old file stays until the new one is whole, so
 *  a crash or a full disk never leaves half a file. */
bool Write(const filesystem::path& path, const nlohmann::json& json, std::string* error = nullptr);
}

#endif
