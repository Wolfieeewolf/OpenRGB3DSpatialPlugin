// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MINECRAFTGAME_H
#define MINECRAFTGAME_H

#include "Game/GameTelemetryBridge.h"
#include "MinecraftGameSettings.h"

#include <functional>

class QWidget;
class QString;
struct GridContext3D;
struct GpuRoomGridOverlayLayer; /* shared/GpuRoomGridOverlay.h (global namespace) */

namespace MinecraftGame
{
RGBColor LerpColor(RGBColor a, RGBColor b, float t);
void WireChildWidgetsToParametersChanged(QWidget* root, const std::function<void()>& on_changed);
QWidget* CreateSettingsWidget(QWidget* parent,
                              Settings& settings,
                              std::uint32_t channels);
QWidget* CreateEffectWidget(QWidget* parent,
                            const QString& title,
                            Settings& settings,
                            std::uint32_t channels,
                            const std::function<void()>& on_changed);
/** One telemetry copy per render frame (not per LED). Publishes room ambilight config once when active. */
const GameTelemetryBridge::TelemetrySnapshot& PrepareRenderFrame(const GridContext3D& grid,
                                                                 const Settings& settings,
                                                                 std::uint32_t channels,
                                                                 float origin_x,
                                                                 float origin_y,
                                                                 float origin_z);
/** What the shader draws, for the lights or for the room grid. */
void FillLayer(::GpuRoomGridOverlayLayer& out,
               const GameTelemetryBridge::TelemetrySnapshot& telemetry,
               const GridContext3D& grid,
               const Settings& settings,
               std::uint32_t channels,
               float origin_x,
               float origin_y,
               float origin_z,
               bool for_lights);
}

#endif
