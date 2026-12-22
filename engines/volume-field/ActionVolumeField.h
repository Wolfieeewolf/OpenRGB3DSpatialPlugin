// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "ActionField.h"

namespace Action
{

/** Effects with a `shader:` / `field:` header: a toolbox `.fs` body, moved and scaled to the clip. */
ActionField& VolumeField();
/** Same root as the Action toolbox `.fx` (finds the `.fs` beside them). */
void SetFieldToolboxDirectory(const filesystem::path& dir);

} // namespace Action
