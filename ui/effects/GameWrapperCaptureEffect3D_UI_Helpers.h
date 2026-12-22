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

/** One depth of the LightFX positions (0 front, 1 middle, 2 rear) as a 3 x 3 picture:
 *  upper row first, left column first. */
inline GameLightingBridge::DeviceSample LightFxFace(const GameLightingBridge::DeviceSample& cube, int depth)
{
    if(!cube.active || !GameWrapperCapture::IsAmbxCubeGrid(cube))
        return cube; /* an older LightFX.dll: one colour */
    GameLightingBridge::DeviceSample face;
    face.active = face.has_grid = true;
    face.grid_rows = face.grid_cols = 3;
    for(std::size_t row = 0; row < 3; ++row)
    {
        const std::size_t from = (row * 3u + (std::size_t)(2 - depth)) * 9u;
        std::copy_n(cube.grid_rgb.begin() + (std::ptrdiff_t)from, 9, face.grid_rgb.begin() + (std::ptrdiff_t)(row * 9u));
    }
    return face;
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

/** How strong a colour is, 0 (grey) to 1. */
inline float Saturation(float r, float g, float b)
{
    const float mx = std::max({r, g, b});
    return mx > 1e-4f ? (mx - std::min({r, g, b})) / mx : 0.0f;
}

inline QString DescribeHue(float r, float g, float b)
{
    const float mx = std::max({r, g, b});
    if(mx < 0.04f)
        return QStringLiteral("black");
    if(Saturation(r, g, b) < 0.18f)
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

inline ChannelLook AnalyzeChannel(const GameLightingBridge::DeviceSample& sample)
{
    ChannelLook look;
    if(!sample.active)
    {
        look.label = QStringLiteral("Nothing yet");
        look.swatch = QColor(20, 20, 20);
        return look;
    }

    double ar = 0, ag = 0, ab = 0, strength = 0;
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
        strength += Saturation(r, g, b);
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

    if(lit <= 0)
    {
        look.label = QStringLiteral("Off");
        look.swatch = QColor(12, 12, 12);
        return look;
    }

    const float r = (float)(ar / lit);
    const float g = (float)(ag / lit);
    const float b = (float)(ab / lit);
    look.swatch = QColor((int)std::lround(r * 255.0f), (int)std::lround(g * 255.0f), (int)std::lround(b * 255.0f));

    /* Strong colours that average out to something much greyer are different colours. */
    if(Saturation(r, g, b) < 0.6 * strength / lit)
    {
        look.label = QStringLiteral("Several colours");
        return look;
    }
    look.label = DescribeHue(r, g, b);
    look.label[0] = look.label[0].toUpper();
    return look;
}

} // namespace GameWrapperCaptureUi
