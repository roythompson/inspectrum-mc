/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace SpectrogramDecimation {

static constexpr int minimumSupportedZoomExponent = -30;
static constexpr int maximumZoomExponent = 10;
static constexpr int asynchronousThreshold = 16;
static constexpr int maximumTimeDecimation = 1 << 30;

inline int timeDecimationForExponent(int exponent)
{
    if (exponent >= 0)
        return 1;
    const int power = std::min(-exponent, -minimumSupportedZoomExponent);
    return 1 << power;
}

inline int fitTimeDecimation(int fftSize, int viewportColumns,
                             std::size_t totalSamples)
{
    if (fftSize <= 0 || viewportColumns <= 0 || totalSamples == 0)
        return 1;
    const long double nativeCapacity = static_cast<long double>(fftSize)
        * viewportColumns;
    const long double requiredDecimation = std::ceil(
        static_cast<long double>(totalSamples) / nativeCapacity);
    return static_cast<int>(std::min<long double>(
        maximumTimeDecimation, std::max<long double>(1, requiredDecimation)));
}

inline int minimumZoomExponentForFit(int fftSize, int viewportColumns,
                                     std::size_t totalSamples)
{
    const int requiredDecimation = fitTimeDecimation(
        fftSize, viewportColumns, totalSamples);
    if (requiredDecimation <= 1)
        return 0;
    const int power = static_cast<int>(std::ceil(std::log2(requiredDecimation)));
    return std::max(minimumSupportedZoomExponent, -power);
}

inline int closestZoomExponent(int fftSize, int viewportColumns,
                               std::size_t targetSamples)
{
    if (fftSize <= 0 || viewportColumns <= 0 || targetSamples == 0)
        return 0;
    int bestExponent = 0;
    long double bestError = std::numeric_limits<long double>::infinity();
    const int minimumExponent = minimumZoomExponentForFit(
        fftSize, viewportColumns, targetSamples);
    for (int exponent = minimumExponent;
         exponent <= maximumZoomExponent; ++exponent) {
        const int zoom = exponent >= 0
            ? std::min(fftSize, 1 << exponent) : 1;
        const int decimation = timeDecimationForExponent(exponent);
        const long double visibleSamples = static_cast<long double>(viewportColumns)
            * (fftSize / zoom) * decimation;
        const long double error = std::abs(
            std::log(visibleSamples / targetSamples));
        if (error < bestError) {
            bestError = error;
            bestExponent = exponent;
        }
    }
    return bestExponent;
}

inline void maxHoldPairs(float *destination, const float *source,
                         std::size_t outputLines, std::size_t binsPerLine)
{
    for (std::size_t line = 0; line < outputLines; ++line) {
        const float *first = source + (line * 2) * binsPerLine;
        const float *second = first + binsPerLine;
        float *output = destination + line * binsPerLine;
        for (std::size_t bin = 0; bin < binsPerLine; ++bin)
            output[bin] = std::max(first[bin], second[bin]);
    }
}

} // namespace SpectrogramDecimation
