/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QString>

// 1, 2 or 5 times a power of ten, near span / targetCount.
double niceStep(double span, int targetCount);

// hz in the unit that suits largestHz, with enough decimals to tell stepHz apart.
QString frequencyText(double hz, double largestHz, double stepHz, bool signedOffset);
