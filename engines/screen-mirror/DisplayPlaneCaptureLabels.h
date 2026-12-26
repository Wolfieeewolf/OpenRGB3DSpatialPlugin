// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DISPLAYPLANE_CAPTURE_LABELS_H
#define DISPLAYPLANE_CAPTURE_LABELS_H

#include "ScreenCaptureManager.h"

#include <algorithm>
#include <string>
#include <vector>

/** "Monitor 1 — DELL U2720Q [Primary] (3840x2160)". */
inline std::string FormatCaptureSourceLabel(const CaptureSourceInfo& source)
{
    std::string label = "Monitor " + std::to_string(source.display_number);
    if(!source.name.empty())
    {
        label += " — " + source.name;
    }
    if(source.is_primary)
    {
        label += " [Primary]";
    }
    if(source.width > 0 && source.height > 0)
    {
        label += " (" + std::to_string(source.width) + "x" + std::to_string(source.height) + ")";
    }
    return label;
}

inline void SortCaptureSourcesByDisplayNumber(std::vector<CaptureSourceInfo>& sources)
{
    std::sort(sources.begin(), sources.end(),
              [](const CaptureSourceInfo& a, const CaptureSourceInfo& b) {
                  return a.display_number < b.display_number;
              });
}

/** An unused screen, the primary one first; with every screen in use, the primary one. */
inline std::string SuggestCaptureSourceId(const std::vector<CaptureSourceInfo>& sources,
                                          const std::vector<std::string>& used_ids)
{
    const CaptureSourceInfo* best = nullptr;
    int best_score = -1;
    for(const CaptureSourceInfo& source : sources)
    {
        const bool unused = std::find(used_ids.begin(), used_ids.end(), source.id) == used_ids.end();
        const int score = (unused ? 2 : 0) + (source.is_primary ? 1 : 0);
        if(score > best_score)
        {
            best       = &source;
            best_score = score;
        }
    }
    return best ? best->id : std::string();
}

#endif
