/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <complex>
#include <cstddef>
#include <functional>
#include <vector>

#include "samplesource.h"

struct SpectrumGridRequest
{
    size_t firstSample = 0;
    size_t lastSample = 0;  // one past the last sample
    int fftSize = 1024;
    bool realSignal = false;
    int maxRows = 512;
    int maxColumns = 1024;
    int lineBudget = 8192;
    // The panel snapshots the rate before dispatch so workers never race a rate edit.
    double sampleRate = -1.0;
};

// Power in dB over a sample range: row 0 is the earliest, column 0 the lowest
// frequency. Each cell is the loudest FFT line and bin that fall in it.
struct SpectrumGrid
{
    int rows = 0;
    int columns = 0;
    std::vector<float> dB;
    size_t firstSample = 0;
    double samplesPerRow = 0.0;
    int linesPerRow = 0;
    int binsPerColumn = 1;
    double lowestOffsetHz = 0.0;
    double highestOffsetHz = 0.0;
    // More lines were needed than the budget allows, so rows hold a spread of them.
    bool sampled = false;
    bool complete = false;
};

SpectrumGrid buildSpectrumGrid(SampleSource<std::complex<float>> &source,
                               const SpectrumGridRequest &request,
                               const std::function<bool()> &cancelled = {});

// Called once per finished block of rows, one call at a time, from a worker thread.
using SpectrumGridRowsDone =
    std::function<void(int firstRow, int rowCount, int columns, const float *cells)>;

enum class SpectrumGridLines { Every, WithinBudget };

// Rows spread over threads. With Every, all FFT lines whatever the budget; the grid equals
// buildSpectrumGrid's with no budget, cell for cell. WithinBudget equals buildSpectrumGrid's.
// Equality relies on the source returning null for a read past count(), as every source here does.
SpectrumGrid buildSpectrumGridParallel(SampleSource<std::complex<float>> &source,
                                       const SpectrumGridRequest &request, int threads,
                                       const SpectrumGridRowsDone &rowsDone = {},
                                       const std::function<bool()> &cancelled = {},
                                       SpectrumGridLines lines = SpectrumGridLines::Every);
