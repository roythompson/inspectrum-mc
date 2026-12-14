/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumgrid.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "fft.h"
#include "spectrumline.h"

SpectrumGrid buildSpectrumGrid(SampleSource<std::complex<float>> &source,
                               const SpectrumGridRequest &request,
                               const std::function<bool()> &cancelled)
{
    SpectrumGrid grid;
    const int fftSize = request.fftSize;
    if (fftSize < 2 || request.lastSample <= request.firstSample || request.maxRows < 1)
        return grid;

    // Half-overlapping Hann windows hear every sample at no less than half power.
    const double lineSpacing = fftSize / 2.0;
    const double range = static_cast<double>(request.lastSample - request.firstSample);
    grid.rows = std::max(1, std::min(request.maxRows, static_cast<int>(range / lineSpacing)));
    grid.firstSample = request.firstSample;
    grid.samplesPerRow = range / grid.rows;
    grid.linesPerRow = std::max(1, static_cast<int>(std::ceil(grid.samplesPerRow / lineSpacing)));
    if (static_cast<long long>(grid.rows) * grid.linesPerRow > request.lineBudget) {
        grid.linesPerRow = std::max(1, request.lineBudget / grid.rows);
        grid.sampled = true;
    }

    const int firstBin = request.realSignal ? fftSize / 2 : 0;
    const int bins = fftSize - firstBin;
    grid.binsPerColumn = 1;
    while (bins / grid.binsPerColumn > request.maxColumns)
        grid.binsPerColumn *= 2;
    grid.columns = bins / grid.binsPerColumn;
    const double rate = source.rate();
    grid.lowestOffsetHz = (static_cast<double>(firstBin) / fftSize - 0.5) * rate;
    grid.highestOffsetHz = (static_cast<double>(firstBin + bins) / fftSize - 0.5) * rate;

    grid.dB.assign(static_cast<size_t>(grid.rows) * grid.columns,
                   -std::numeric_limits<float>::infinity());
    FFT fft(fftSize, FFTW_ESTIMATE);
    const std::vector<float> window = hannWindow(fftSize);
    std::vector<float> line(fftSize);
    const double lineStep = grid.samplesPerRow / grid.linesPerRow;

    for (int row = 0; row < grid.rows; ++row) {
        float *cells = grid.dB.data() + static_cast<size_t>(row) * grid.columns;
        for (int index = 0; index < grid.linesPerRow; ++index) {
            if (cancelled && cancelled())
                return grid;
            const size_t centre = request.firstSample + static_cast<size_t>(
                row * grid.samplesPerRow + (index + 0.5) * lineStep);
            computeSpectrumLine(source, fft, window.data(), fftSize, centre, line.data());
            for (int bin = 0; bin < bins; ++bin) {
                float &cell = cells[bin / grid.binsPerColumn];
                cell = std::max(cell, line[firstBin + bin]);
            }
        }
    }
    grid.complete = true;
    return grid;
}
