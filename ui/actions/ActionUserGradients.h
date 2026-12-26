// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "Action.h"
#include "filesystem.h"
#include <QPixmap>
#include <QString>
#include <vector>

namespace ActionUserGradients
{

struct Entry
{
    QString id;
    QString label;
    std::vector<Action::GradientStop> stops;
    bool customized = false; /* the user's own, or a built-in one they changed */
};

/** The ones to offer: built-in (as the user changed them, without the removed ones), then the user's own. */
std::vector<Entry> Visible(const filesystem::path& path);
/** Built-in ones the user removed. */
std::vector<Entry> Hidden(const filesystem::path& path);
/** Saves a gradient under this id, new or not. */
bool Replace(const filesystem::path& path, const QString& id, const QString& label, const std::vector<Action::GradientStop>& stops);
bool Remove(const filesystem::path& path, const QString& id);
bool Reset(const filesystem::path& path, const QString& id);
bool IsBuiltin(const QString& id);
/** False when it is a built-in one as it came: Action::ApplyGradientPresetId does those. */
bool Apply(Action::Clip* clip, const QString& preset_id, const filesystem::path& path);
QPixmap Preview(const std::vector<Action::GradientStop>& stops, int w = 36, int h = 14);
QString MakeId(const QString& label);

} // namespace ActionUserGradients
