// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALCONTROLLERLISTBACKING_H
#define SPATIALCONTROLLERLISTBACKING_H

#include "SpatialControllerEntryKey.h"

#include <QString>
#include <vector>

/** The rows behind the Available Controllers and Controllers in Scene cards. A device in the
    scene has no key: its place among the rows without one is its place in the scene. */
class SpatialControllerListBacking
{
public:
    int count() const { return (int)rows_.size(); }
    void clear() { rows_.clear(); }

    void append(const QString& text) { rows_.push_back({text, QString(), false, {}}); }
    void append(const QString& text, const SpatialControllerEntryKey& key, const QString& subtitle = QString())
    {
        rows_.push_back({text, subtitle, true, key});
    }
    void removeAt(int row)
    {
        if(has(row))
        {
            rows_.erase(rows_.begin() + row);
        }
    }

    QString textAt(int row) const { return has(row) ? rows_[(size_t)row].text : QString(); }
    QString subtitleAt(int row) const { return has(row) ? rows_[(size_t)row].subtitle : QString(); }
    void setTextAt(int row, const QString& text)
    {
        if(has(row))
        {
            rows_[(size_t)row].text = text;
        }
    }

    bool hasKey(int row) const { return has(row) && rows_[(size_t)row].has_key; }
    SpatialControllerEntryKey keyAt(int row) const
    {
        return has(row) ? rows_[(size_t)row].key : SpatialControllerEntryKey();
    }
    void setKeyAt(int row, const SpatialControllerEntryKey& key)
    {
        if(has(row))
        {
            rows_[(size_t)row].key = key;
        }
    }
    int findKey(const SpatialControllerEntryKey& key) const
    {
        for(int row = 0; row < count(); row++)
        {
            if(hasKey(row) && keyAt(row) == key)
            {
                return row;
            }
        }
        return -1;
    }

private:
    struct Row
    {
        QString                   text;
        QString                   subtitle;
        bool                      has_key = false;
        SpatialControllerEntryKey key;
    };

    bool has(int row) const { return row >= 0 && row < count(); }

    std::vector<Row> rows_;
};

#endif
