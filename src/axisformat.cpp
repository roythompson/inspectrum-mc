/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "axisformat.h"

#include <algorithm>
#include <cmath>

double niceStep(double span, int targetCount)
{
    const double raw = span / std::max(1, targetCount);
    const double magnitude = std::pow(10.0, std::floor(std::log10(raw)));
    for (double multiple : {1.0, 2.0, 5.0}) {
        if (raw <= multiple * magnitude)
            return multiple * magnitude;
    }
    return 10.0 * magnitude;
}

QString frequencyText(double hz, double largestHz, double stepHz, bool signedOffset)
{
    struct Unit { double scale; const char *name; };
    const Unit units[] = {{1e9, "GHz"}, {1e6, "MHz"}, {1e3, "kHz"}, {1.0, "Hz"}};
    Unit unit = units[3];
    for (const Unit &candidate : units) {
        if (std::abs(largestHz) >= candidate.scale) {
            unit = candidate;
            break;
        }
    }
    const int decimals = std::max(0, static_cast<int>(
        std::ceil(-std::log10(stepHz / unit.scale) - 1e-9)));
    const QString number = QString::number(hz / unit.scale, 'f', decimals);
    const QString sign = signedOffset && hz > 0.0 ? QStringLiteral("+") : QString();
    return sign + number + QLatin1Char(' ') + QLatin1String(unit.name);
}
