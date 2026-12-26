// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef HEXCOLOR_H
#define HEXCOLOR_H

#include "RGBControllerInterface.h"

/** A colour written as 0xRRGGBB, the way files have it. ToRGBColor puts no brackets around what it is
 *  given, so it only gets finished values. */
inline RGBColor ColorFromHexValue(unsigned int rrggbb)
{
    const unsigned int r = (rrggbb >> 16) & 0xFF;
    const unsigned int g = (rrggbb >> 8) & 0xFF;
    const unsigned int b = rrggbb & 0xFF;
    return ToRGBColor(r, g, b);
}

#endif
