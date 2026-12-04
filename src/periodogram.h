/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include "fft.h"
#include "samplesource.h"

#include <complex>
#include <memory>
#include <vector>

// Power spectrum in dB, scaled like the spectrogram, with DC in the middle bin.
class PeriodogramCalculator
{
public:
    explicit PeriodogramCalculator(int fftSize);
    int fftSize() const { return size; }
    // Averages the linear power of `averages` consecutive FFTs centred on sample.
    std::vector<float> compute(SampleSource<std::complex<float>> &source,
                               size_t sample, int averages);

private:
    int size;
    std::unique_ptr<FFT> fft;
    std::vector<float> window;
};
