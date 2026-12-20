// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace SoftEmit
{

/** Mean-color foreground window (or desktop) into 9×3 amBX GW01 grid. */
bool EmitForegroundMeanColor(bool desktop);

/** Start a ~12 Hz background emitter (idempotent). */
void StartBackgroundEmitter(bool desktop);

void StopBackgroundEmitter();

} // namespace SoftEmit
