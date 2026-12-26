// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALCONTROLLERENTRYKEY_H
#define SPATIALCONTROLLERENTRYKEY_H

#include <QMetaType>
#include <QPair>

/** What a card stands for: an OpenRGB device's index and 0 or a part, or one of the kinds
    below and which one (library index, reference point index, display plane or prop id). */
using SpatialControllerEntryKey = QPair<int, int>;

enum SpatialControllerEntryKind : int
{
    EntryCustomController = -1,
    EntryReferencePoint   = -2,
    EntryDisplayPlane     = -3,
    EntrySceneProp        = -4,
};

Q_DECLARE_METATYPE(SpatialControllerEntryKey)

#endif
