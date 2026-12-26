// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef FILEPATHS_H
#define FILEPATHS_H

#include "filesystem.h"

#include <QString>

#include <string>
#include <system_error>

/** Paths to and from text, and checks that a path stays where it belongs.
 *  All our text is UTF-8, but on Windows path::string() and path(std::string) use the old code page: a
 *  user name with a letter it doesn't have would throw or lead nowhere. So always go through these. */
namespace FilePaths
{
inline std::string ToUtf8(const filesystem::path& path)
{
    return path.u8string();
}

inline QString ToQString(const filesystem::path& path)
{
    return QString::fromStdU16String(path.u16string());
}

inline filesystem::path FromUtf8(const std::string& text)
{
    return filesystem::u8path(text);
}

inline filesystem::path FromQString(const QString& text)
{
    return filesystem::path(text.toStdU16String());
}

inline bool HasDotDot(const filesystem::path& path)
{
    for(const filesystem::path& part : path)
    {
        if(part == "..")
        {
            return true;
        }
    }
    return false;
}

/** Whether `path`, which need not exist yet, is `root` or below it. */
inline bool StaysUnder(const filesystem::path& root, const filesystem::path& path)
{
    if(root.empty() || path.empty() || HasDotDot(path))
    {
        return false;
    }
    std::error_code root_error;
    std::error_code path_error;
    const filesystem::path whole_root = filesystem::weakly_canonical(root, root_error);
    const filesystem::path whole_path = filesystem::weakly_canonical(path, path_error);
    if(root_error || path_error || whole_root.empty() || whole_path.empty())
    {
        return false;
    }
    filesystem::path::const_iterator at = whole_path.begin();
    for(const filesystem::path& part : whole_root)
    {
        if(at == whole_path.end() || *at != part)
        {
            return false;
        }
        ++at;
    }
    return true;
}

/** One file or folder name: no separators, no "..", not absolute. */
inline bool IsLeaf(const std::string& name)
{
    const filesystem::path path = FromUtf8(name);
    return !name.empty() && name != "." && name != ".." && !path.is_absolute() && path.has_filename()
           && path.filename() == path;
}
}

#endif
