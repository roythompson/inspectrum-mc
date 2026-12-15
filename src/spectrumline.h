/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <complex>
#include <vector>

#include "fft.h"
#include "samplesource.h"

std::vector<float> hannWindow(int size);

// Writes fftSize powers in dB, lowest frequency first, from the windowed FFT
// centred on sample; minus infinity where the samples are not available.
void computeSpectrumLine(SampleSource<std::complex<float>> &source, FFT &fft,
                         const float *window, int fftSize, size_t sample,
                         float *destination);

// The same line from fftSize samples already read; scratch holds fftSize values and may be samples.
void spectrumLineFromSamples(const std::complex<float> *samples, std::complex<float> *scratch,
                             FFT &fft, const float *window, int fftSize, float *destination);
