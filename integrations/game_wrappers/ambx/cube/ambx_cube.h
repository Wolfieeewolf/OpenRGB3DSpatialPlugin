// SPDX-License-Identifier: GPL-2.0-or-later
// Shared amBX 3×3×3 cube → 9×3 GW01 helpers (shim + CamBXCOM).

#ifndef OPENRGB_AMBX_CUBE_H
#define OPENRGB_AMBX_CUBE_H

#include "../player/ambx_player.h"

#include <cstdint>

namespace AmbxCube
{

constexpr int kCompassRows = 3;
constexpr int kCompassCols = 3;
constexpr int kHeightLayers = 3;
constexpr int kGridRows = kHeightLayers * kCompassRows; /* 9 */
constexpr int kGridCols = kCompassCols;                 /* 3 */
constexpr int kGridCells = kGridRows * kGridCols;       /* 27 */

/* Location / height bit masks (amBX SDK amBX_Types.h). */
constexpr std::uint32_t kLocEverywhere = 0;
constexpr std::uint32_t kLocNorth = 1;
constexpr std::uint32_t kLocNorthEast = 2;
constexpr std::uint32_t kLocEast = 4;
constexpr std::uint32_t kLocSouthEast = 8;
constexpr std::uint32_t kLocSouth = 16;
constexpr std::uint32_t kLocSouthWest = 32;
constexpr std::uint32_t kLocWest = 64;
constexpr std::uint32_t kLocNorthWest = 128;
constexpr std::uint32_t kLocCenter = 256;

constexpr std::uint32_t kHeightAny = 0;
constexpr std::uint32_t kHeightEvery = 1;
constexpr std::uint32_t kHeightTop = 2;
constexpr std::uint32_t kHeightMiddle = 4;
constexpr std::uint32_t kHeightBottom = 8;

float Clamp01(float v);
std::uint32_t ToColorRef(float r, float g, float b);

/** Compass bitmask → cells inside one 3×3 floor plan (row 0 = North). */
void LocationToCompassCells(std::uint32_t loc, int* cells, int* count);

/** Height bitmask → strata indices (0=Top, 1=Middle, 2=Bottom). */
void HeightToLayers(std::uint32_t height, int* layers, int* count);

/** Map loc×height → indices in the 9×3 cube grid. */
void LocHeightToCubeCells(std::uint32_t loc, std::uint32_t height, int* cells, int* count);

/**
 * Paint a compass Frame onto a 9×3 ColorRef grid (zeros first).
 * `height_mask`: kHeightEvery / kHeightAny / 0 → all layers; else Top/Middle/Bottom bits.
 * Zinc markup has no height tags — callers pass kHeightEvery (Philips “any”).
 */
void FrameToGrid(const AmbxPlayer::Frame& frame, std::uint32_t* grid27, std::uint32_t height_mask = kHeightEvery);

/** Emit a 9×3 ColorRef grid on the Keyboard GW01 slot (source amBX). */
/** `flush=false` stages the grid for a later FlushDevices (with AmbxAux). */
void EmitGrid(const std::uint32_t* grid27, bool flush = true);

/** Emit fan/rumble/waveform AmbxAux sideband (9 compass cells) from a player Frame. */
void EmitFrameAux(const AmbxPlayer::Frame& frame);

/**
 * Render player frame and flush GW01 (+ aux when fan/rumble set).
 * Height: OPENRGB_AMBX_MARKUP_HEIGHT=middle|all (default all = Every).
 */
void EmitPlayerFrame(const AmbxPlayer::Frame& frame);

} // namespace AmbxCube

#endif
