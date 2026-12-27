// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionCatalog.h"
#include "FilePaths.h"

#include <QFile>
#include <QTextStream>
#include <algorithm>
#include <system_error>

namespace ActionCatalog
{

static bool ReadEntry(const filesystem::path& file, const QString& section, Entry* out)
{
    QFile handle(FilePaths::ToQString(file));
    if(!handle.open(QIODevice::ReadOnly))
    {
        return false;
    }
    out->id = FilePaths::ToQString(file.stem());
    out->name = out->id;
    out->section = section;
    QTextStream stream(&handle);
    while(!stream.atEnd())
    {
        const QString line = stream.readLine().trimmed();
        if(line.isEmpty() || line.startsWith(QLatin1Char('#')))
        {
            continue;
        }
        const int colon = line.indexOf(':');
        if(colon < 0)
        {
            break;
        }
        const QString key = line.left(colon).trimmed();
        const QString val = line.mid(colon + 1).trimmed();
        if(key == QStringLiteral("name"))
        {
            out->name = val.isEmpty() ? out->id : val;
        }
        else if(key == QStringLiteral("description"))
        {
            out->description = val;
        }
        else if(key == QStringLiteral("knobs"))
        {
            const QStringList parts = val.split(' ', Qt::SkipEmptyParts);
            for(const QString& knob : parts)
            {
                if(knob == QStringLiteral("color_to"))
                {
                    out->knob_color_to = true;
                }
                else if(knob == QStringLiteral("direction"))
                {
                    out->knob_direction = true;
                }
                else if(knob == QStringLiteral("pulse"))
                {
                    out->knob_pulse = true;
                }
                else if(knob == QStringLiteral("media_path"))
                {
                    out->knob_media_path = true;
                }
                else if(knob == QStringLiteral("media_text"))
                {
                    out->knob_media_text = true;
                }
            }
        }
        else if(key == QStringLiteral("icon"))
        {
            out->icon.push_back(val);
        }
        else if(key == QStringLiteral("swatch"))
        {
            const QStringList parts = val.split(' ', Qt::SkipEmptyParts);
            if(parts.size() >= 3)
            {
                out->swatch = QColor(parts.at(0).toInt(), parts.at(1).toInt(), parts.at(2).toInt());
            }
        }
        else if(key == QStringLiteral("colors"))
        {
            for(const QString& hex : val.split(' ', Qt::SkipEmptyParts))
            {
                out->colors.push_back(QColor(QLatin1Char('#') + hex));
            }
        }
        else if(key == QStringLiteral("seconds"))
        {
            out->seconds = std::max(0.1, val.toDouble());
        }
        else if(key == QStringLiteral("towards"))
        {
            const QStringList ways = {"left", "right", "up", "down", "forward", "back"}; /* as in Action::Direction */
            const qsizetype way = ways.indexOf(val);
            out->towards_room = way >= 0;
            out->towards = (Action::Direction)std::max<qsizetype>(0, way);
        }
    }
    return true;
}

void SetStartColors(Action::Clip* clip, const Entry& entry)
{
    const QList<QColor> colors = entry.colors.isEmpty() ? QList<QColor>{entry.swatch} : entry.colors;
    clip->gradient.clear();
    for(qsizetype i = 0; i < colors.size(); ++i)
    {
        const QColor& c = colors.at(i);
        clip->gradient.push_back({(float)i / (float)std::max<qsizetype>(1, colors.size() - 1), ToRGBColor(c.red(), c.green(), c.blue())});
    }
    clip->color = clip->color_from = clip->gradient.front().color;
    clip->color_to = clip->gradient.back().color;
}

static void ReadEffectFiles(const filesystem::path& dir, const QString& section, QList<Entry>* out)
{
    std::error_code ec;
    std::vector<filesystem::path> files;
    for(const filesystem::directory_entry& item : filesystem::directory_iterator(dir, ec))
    {
        if(item.is_regular_file(ec) && item.path().extension() == ".fx")
        {
            files.push_back(item.path());
        }
    }
    std::sort(files.begin(), files.end());
    for(const filesystem::path& file : files)
    {
        Entry entry;
        if(ReadEntry(file, section, &entry))
        {
            out->push_back(entry);
        }
    }
}

static std::vector<filesystem::path> SubFolders(const filesystem::path& dir)
{
    std::vector<filesystem::path> folders;
    std::error_code ec;
    for(const filesystem::directory_entry& item : filesystem::directory_iterator(dir, ec))
    {
        if(item.is_directory(ec))
        {
            folders.push_back(item.path());
        }
    }
    std::sort(folders.begin(), folders.end());
    return folders;
}

/* Read once: the timeline asks for them while painting. A section's files can sit in folders of their own. */
QList<Entry> LoadEntries(const filesystem::path& dir)
{
    static filesystem::path s_cached_dir;
    static QList<Entry> s_cached;
    if(dir == s_cached_dir && !s_cached.isEmpty())
    {
        return s_cached;
    }

    QList<Entry> entries;
    for(const filesystem::path& section_dir : SubFolders(dir))
    {
        const QString section = FilePaths::ToQString(section_dir.filename());
        ReadEffectFiles(section_dir, section, &entries);
        for(const filesystem::path& group : SubFolders(section_dir))
        {
            ReadEffectFiles(group, section, &entries);
        }
    }
    s_cached_dir = dir;
    s_cached = entries;
    return entries;
}

} // namespace ActionCatalog
