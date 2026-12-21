// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "Game/GameLightingBridge.h"
#include "GameWrapperCapture.h"

#include <QColor>
#include <QMap>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <string>

namespace GameWrapperCaptureUi
{

struct SpatialDestInfo
{
    GameWrapperCapture::TargetDevice target;
    const char* label;
    const char* short_name;
};

inline const SpatialDestInfo kSpatialDestinations[] = {
    {GameWrapperCapture::TargetDevice::WholeRoom, "Whole room (any LED)", "whole room"},
    {GameWrapperCapture::TargetDevice::Desk, "Desk / mid band", "desk"},
    {GameWrapperCapture::TargetDevice::Floor, "Floor", "floor"},
    {GameWrapperCapture::TargetDevice::Ceiling, "Ceiling", "ceiling"},
    {GameWrapperCapture::TargetDevice::Left, "Left side", "left"},
    {GameWrapperCapture::TargetDevice::Right, "Right side", "right"},
};

struct ChannelLook
{
    QString label;
    QColor swatch;
    int lit = 0;
    float mean_r = 0;
    float mean_g = 0;
    float mean_b = 0;
    float variance = 0;
};

inline QString SpatialShortName(GameWrapperCapture::TargetDevice target)
{
    for(const SpatialDestInfo& d : kSpatialDestinations)
    {
        if(d.target == target)
            return QString::fromUtf8(d.short_name);
    }
    return QStringLiteral("?");
}

inline QString ControllerShortLabel(const std::string& key)
{
    const QString q = QString::fromStdString(key);
    if(q.startsWith(QStringLiteral("custom:")))
        return q.mid(7);
    const int at = q.indexOf(QLatin1Char('@'));
    QString name = at > 0 ? q.left(at) : q;
    if(name.size() > 28)
        name = name.left(25) + QStringLiteral("\u2026");
    return name;
}

/** Names for a list of placed lights: "(2)", "(3)" on repeats so two lights with the same name
 *  can be told apart. The "[Custom] " tag stays (user-made controllers). Same order as `labels`. */
inline QStringList LightNames(const QStringList& labels)
{
    QStringList out;
    QMap<QString, int> seen;
    QMap<QString, int> total;
    for(const QString& n : labels)
        ++total[n];
    for(const QString& n : labels)
    {
        const int k = ++seen[n];
        out << ((total[n] > 1 && k > 1) ? QStringLiteral("%1 (%2)").arg(n).arg(k) : n);
    }
    return out;
}

inline QString PickSummary(const GameWrapperCapture::LightPick& pick)
{
    QStringList parts;
    for(const std::string& key : pick.controllers)
        parts << ControllerShortLabel(key);
    for(GameWrapperCapture::TargetDevice t : pick.ListedSpatialTargets())
        parts << SpatialShortName(t);
    if(parts.isEmpty())
        return QStringLiteral("No lights chosen");
    if(parts.size() > 3)
        return QStringLiteral("%1 +%2 more")
            .arg(parts.mid(0, 2).join(QStringLiteral(", ")))
            .arg(parts.size() - 2);
    return parts.join(QStringLiteral(", "));
}

inline QString TargetsSummary(const GameWrapperCapture::DeviceMapping& map)
{
    if(!map.enabled || !map.HasAnyDestination())
        return QStringLiteral("No lights chosen");
    if(map.HasAnyLinkSlot())
    {
        int set = 0;
        for(const GameWrapperCapture::LightPick& slot : map.link_slots)
            set += slot.HasAnyDestination() ? 1 : 0;
        return QStringLiteral("%1 of %2 link colours placed").arg(set).arg(GameWrapperCapture::kChromaLinkSlots);
    }
    return PickSummary(map);
}

inline QString DescribeHue(float r, float g, float b)
{
    const float mx = std::max({r, g, b});
    if(mx < 0.04f)
        return QStringLiteral("black");
    const float mn = std::min({r, g, b});
    const float sat = (mx > 1e-4f) ? ((mx - mn) / mx) : 0.0f;
    if(sat < 0.18f)
    {
        if(mx > 0.85f)
            return QStringLiteral("white");
        if(mx > 0.45f)
            return QStringLiteral("grey");
        return QStringLiteral("dim");
    }
    if(r >= g && r >= b)
    {
        if(g > 0.45f * r && b < 0.35f * r)
            return QStringLiteral("orange");
        if(g > 0.55f * r)
            return QStringLiteral("yellow");
        return QStringLiteral("red");
    }
    if(g >= r && g >= b)
    {
        if(b > 0.45f * g && r < 0.35f * g)
            return QStringLiteral("cyan");
        return QStringLiteral("green");
    }
    if(r > 0.45f * b && g < 0.35f * b)
        return QStringLiteral("magenta");
    return QStringLiteral("blue");
}

/** "Red", or "Red, moving" when the colours shift across the device. */
inline QString ColourWords(const QString& hue, bool moving)
{
    QString h = hue;
    if(!h.isEmpty())
        h[0] = h[0].toUpper();
    return moving ? QStringLiteral("%1, moving").arg(h) : h;
}

inline ChannelLook AnalyzeChannel(const GameLightingBridge::DeviceSample& sample)
{
    ChannelLook look;
    if(!sample.active)
    {
        look.label = QStringLiteral("Nothing yet");
        look.swatch = QColor(20, 20, 20);
        return look;
    }

    double ar = 0, ag = 0, ab = 0;
    int lit = 0;
    const int rows = sample.has_grid ? (int)sample.grid_rows : 1;
    const int cols = sample.has_grid ? (int)sample.grid_cols : 1;
    const int cells = std::max(1, rows * cols);

    auto accumulate = [&](float r, float g, float b) {
        if(r + g + b < 0.02f)
            return;
        ar += r;
        ag += g;
        ab += b;
        ++lit;
    };

    if(sample.has_grid && rows > 0 && cols > 0)
    {
        for(int i = 0; i < cells; ++i)
        {
            accumulate(sample.grid_rgb[(size_t)i * 3u + 0] / 255.0f,
                       sample.grid_rgb[(size_t)i * 3u + 1] / 255.0f,
                       sample.grid_rgb[(size_t)i * 3u + 2] / 255.0f);
        }
    }
    else
    {
        accumulate(sample.r, sample.g, sample.b);
    }

    look.lit = lit;
    if(lit <= 0)
    {
        look.label = QStringLiteral("Off");
        look.swatch = QColor(12, 12, 12);
        return look;
    }

    look.mean_r = (float)(ar / lit);
    look.mean_g = (float)(ag / lit);
    look.mean_b = (float)(ab / lit);
    look.swatch = QColor((int)std::lround(look.mean_r * 255.0f),
                         (int)std::lround(look.mean_g * 255.0f),
                         (int)std::lround(look.mean_b * 255.0f));

    if(sample.has_grid && lit > 1)
    {
        double vr = 0, vg = 0, vb = 0;
        for(int i = 0; i < cells; ++i)
        {
            const float r = sample.grid_rgb[(size_t)i * 3u + 0] / 255.0f;
            const float g = sample.grid_rgb[(size_t)i * 3u + 1] / 255.0f;
            const float b = sample.grid_rgb[(size_t)i * 3u + 2] / 255.0f;
            if(r + g + b < 0.02f)
                continue;
            vr += (r - look.mean_r) * (r - look.mean_r);
            vg += (g - look.mean_g) * (g - look.mean_g);
            vb += (b - look.mean_b) * (b - look.mean_b);
        }
        look.variance = (float)std::sqrt((vr + vg + vb) / (double)lit);
    }

    look.label = ColourWords(DescribeHue(look.mean_r, look.mean_g, look.mean_b),
                             sample.has_grid && cells >= 20 && look.variance > 0.12f);
    return look;
}

} // namespace GameWrapperCaptureUi
