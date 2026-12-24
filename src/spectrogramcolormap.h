/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <array>
#include <QColor>

// Entry 0 colours Power max and entry 255 Power min. An invalid tint gives the
// default hue ramp; a valid one fades that colour to black.
std::array<QRgb, 256> spectrogramColormap(const QColor &tint);
