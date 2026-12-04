/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "periodogram.h"

#include <algorithm>
#include <cmath>
#include <limits>

PeriodogramCalculator::PeriodogramCalculator(int fftSize)
    : size(fftSize), fft(new FFT(fftSize, FFTW_ESTIMATE)), window(fftSize)
{
    // The spectrogram's Hann window, so both views read the same power.
    for (int index = 0; index < size; ++index)
        window[index] = 0.5f * (1.0f - std::cos(2.0 * M_PI * index / (size - 1)));
}

std::vector<float> PeriodogramCalculator::compute(
    SampleSource<std::complex<float>> &source, size_t sample, int averages)
{
    averages = std::max(1, averages);
    const size_t span = static_cast<size_t>(size) * static_cast<size_t>(averages);
    size_t firstSample = sample > span / 2 ? sample - span / 2 : 0;
    // Near the end, slide the window back so the last samples still get a full FFT.
    const size_t count = source.count();
    if (sample < count && count >= span && firstSample > count - span)
        firstSample = count - span;

    std::vector<double> linear(size, 0.0);
    int frames = 0;
    for (int frame = 0; frame < averages; ++frame) {
        auto buffer = source.getSamples(
            firstSample + static_cast<size_t>(frame) * size, size);
        if (!buffer)
            continue;
        for (int index = 0; index < size; ++index)
            buffer[index] *= window[index];
        fft->process(buffer.get(), buffer.get());
        const float scale = 1.0f / size;
        for (int index = 0; index < size; ++index) {
            const auto value = buffer[index ^ (size >> 1)] * scale;
            linear[index] += std::norm(value);
        }
        ++frames;
    }

    std::vector<float> power(size, -std::numeric_limits<float>::infinity());
    if (frames == 0)
        return power;
    for (int index = 0; index < size; ++index)
        power[index] = static_cast<float>(10.0 * std::log10(linear[index] / frames));
    return power;
}
