/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "timelinemagnitude.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

double windowPower(
    const std::shared_ptr<SampleSource<std::complex<float>>> &source,
    size_t start, size_t length)
{
    const auto samples = source->getSamples(start, length);
    if (!samples || length == 0)
        return -1.0;
    double power = 0.0;
    for (size_t index = 0; index < length; ++index)
        power += std::norm(samples[index]);
    return power / length;
}

}

std::vector<float> TimelineMagnitude::summarize(
    const std::shared_ptr<SampleSource<std::complex<float>>> &source,
    size_t timelineSamples, size_t binCount, size_t maximumSamplesPerBin)
{
    if (!source || timelineSamples == 0 || binCount == 0
        || maximumSamplesPerBin == 0)
        return {};

    binCount = std::min(binCount, timelineSamples);
    std::vector<float> result(
        binCount, std::numeric_limits<float>::quiet_NaN());
    constexpr size_t PreferredWindow = 1024;

    for (size_t bin = 0; bin < binCount; ++bin) {
        const size_t start = static_cast<size_t>(
            static_cast<long double>(timelineSamples) * bin / binCount);
        const size_t end = static_cast<size_t>(
            static_cast<long double>(timelineSamples) * (bin + 1) / binCount);
        const size_t length = end - start;
        if (length == 0)
            continue;

        double peakPower = -1.0;
        if (length <= maximumSamplesPerBin) {
            peakPower = windowPower(source, start, length);
        } else {
            const size_t windowLength = std::min(PreferredWindow, maximumSamplesPerBin);
            const size_t windowCount = std::max<size_t>(
                1, maximumSamplesPerBin / windowLength);
            for (size_t window = 0; window < windowCount; ++window) {
                const size_t offset = windowCount == 1 ? (length - windowLength) / 2
                    : static_cast<size_t>(static_cast<long double>(length - windowLength)
                                          * window / (windowCount - 1));
                peakPower = std::max(
                    peakPower, windowPower(source, start + offset, windowLength));
            }
        }
        if (peakPower >= 0.0) {
            result[bin] = static_cast<float>(
                10.0 * std::log10(std::max(peakPower, 1.0e-20)));
        }
    }
    return result;
}
