// SPDX-License-Identifier: GPL-2.0-or-later
// Metamorphabet amBX mod: runs the .fx rules on what the game reports and works out the 27 lights,
// the fans and the rumble. No window, socket or DLL code here, and time is handed in, so the
// tests can play a whole letter without the game.
#pragma once
#include <string>

namespace MetaEngine
{

struct Rgb
{
    float r = 0, g = 0, b = 0;
};

constexpr int kCells = 27; /* height (top, middle, bottom) * 9 + spot (NW N NE / W C E / SW S SE) */
constexpr int kSpots = 9;

struct Rumble
{
    std::string wave;
    float level = 0, speed = 1;
};

struct Output
{
    Rgb light[kCells];
    float fan[kSpots]{};
    Rumble rumble[kSpots];
};

/* Read the game's palettes.xml; false when it is missing (effects then use their own colours). */
bool LoadPalettes(const std::string& path);

/* Read the .fx file and what it includes. Later calls read again only if a file changed.
   Returns the number of rules, or -1 when nothing had to be read or the file is missing. */
int LoadFx(const std::string& path);

/* One line from the mod in the game (see meta_shim.cpp for the format). */
void Line(const std::string& line, double now);

/* Work out this moment. While not active everything fades to dark and is still. */
void Tick(double now, bool active, Output& out);

/* Fans and rumble off at once (the game is no longer in front). */
void StopFeel();

/* The game has gone: the next start begins cleanly. */
void Reset(double now);

} // namespace MetaEngine
