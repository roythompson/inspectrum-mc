/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumline.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "util.h"

std::vector<float> hannWindow(int size)
{
    std::vector<float> window(size);
    for (int index = 0; index < size; ++index)
        window[index] = 0.5f * (1.0f - cos(Tau * index / (size - 1)));
    return window;
}

void computeSpectrumLine(SampleSource<std::complex<float>> &source, FFT &fft,
                         const float *window, int fftSize, size_t sample,
                         float *destination)
{
    // Centre the FFT on sample unless that would start before the recording.
    const size_t firstSample = sample > static_cast<size_t>(fftSize / 2)
        ? sample - fftSize / 2 : 0;
    auto buffer = source.getSamples(firstSample, fftSize);
    if (!buffer) {
        std::fill(destination, destination + fftSize,
                  -std::numeric_limits<float>::infinity());
        return;
    }
    spectrumLineFromSamples(buffer.get(), buffer.get(), fft, window, fftSize, destination);
}

void spectrumLineFromSamples(const std::complex<float> *samples, std::complex<float> *scratch,
                             FFT &fft, const float *window, int fftSize, float *destination)
{
    for (int index = 0; index < fftSize; ++index)
        scratch[index] = samples[index] * window[index];
    fft.process(scratch, scratch);

    const float invFFTSize = 1.0f / fftSize;
    const float logMultiplier = 10.0f / log2f(10.0f);
    for (int index = 0; index < fftSize; ++index) {
        // FFTW puts DC first; swapping halves puts the lowest frequency first.
        const int reordered = index ^ (fftSize >> 1);
        const auto value = scratch[reordered] * invFFTSize;
        const float power = value.real() * value.real() + value.imag() * value.imag();
        destination[index] = log2f(power) * logMultiplier;
    }
}
