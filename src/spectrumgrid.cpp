/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumgrid.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <mutex>
#include <system_error>
#include <thread>

#include "fft.h"
#include "spectrumline.h"

namespace {

// The most samples one read takes, beyond the overlap a line needs.
constexpr size_t blockSamples = size_t(1) << 20;

// Rows, extent and an empty dB array; rows stays 0 for a request with nothing to build.
SpectrumGrid gridShape(double rate, const SpectrumGridRequest &request, bool everyLine)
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
    if (!everyLine && static_cast<long long>(grid.rows) * grid.linesPerRow > request.lineBudget) {
        grid.linesPerRow = std::max(1, request.lineBudget / grid.rows);
        grid.sampled = true;
    }

    const int firstBin = request.realSignal ? fftSize / 2 : 0;
    const int bins = fftSize - firstBin;
    grid.binsPerColumn = 1;
    while (bins / grid.binsPerColumn > request.maxColumns)
        grid.binsPerColumn *= 2;
    grid.columns = bins / grid.binsPerColumn;
    grid.lowestOffsetHz = (static_cast<double>(firstBin) / fftSize - 0.5) * rate;
    grid.highestOffsetHz = (static_cast<double>(firstBin + bins) / fftSize - 0.5) * rate;
    grid.dB.assign(static_cast<size_t>(grid.rows) * grid.columns,
                   -std::numeric_limits<float>::infinity());
    return grid;
}

size_t lineCentre(const SpectrumGrid &grid, int row, int index)
{
    const double lineStep = grid.samplesPerRow / grid.linesPerRow;
    return grid.firstSample + static_cast<size_t>(row * grid.samplesPerRow + (index + 0.5) * lineStep);
}

// The first sample of the FFT for a line, as computeSpectrumLine places it.
size_t lineStart(size_t centre, int fftSize)
{
    return centre > static_cast<size_t>(fftSize / 2) ? centre - fftSize / 2 : 0;
}

void holdLine(const SpectrumGrid &grid, const SpectrumGridRequest &request, const float *line,
              float *cells)
{
    const int firstBin = request.realSignal ? request.fftSize / 2 : 0;
    const int bins = request.fftSize - firstBin;
    for (int bin = 0; bin < bins; ++bin) {
        float &cell = cells[bin / grid.binsPerColumn];
        cell = std::max(cell, line[firstBin + bin]);
    }
}

// Computes rows [firstRow, lastRow), reading each stretch of samples once. False if cancelled.
class RowWorker
{
public:
    RowWorker(SampleSource<std::complex<float>> &source, const SpectrumGridRequest &request,
              SpectrumGrid &grid)
        : source(source), request(request), grid(grid), fft(request.fftSize, FFTW_ESTIMATE),
          window(hannWindow(request.fftSize)), line(request.fftSize), scratch(request.fftSize)
    {
    }

    bool build(int firstRow, int lastRow, const std::function<bool()> &cancelled)
    {
        const int fftSize = request.fftSize;
        readLength = blockSamples + fftSize;
        const size_t count = source.count();
        const size_t taskEnd = std::min(
            count, lineStart(lineCentre(grid, lastRow - 1, grid.linesPerRow - 1), fftSize) + fftSize);
        // Lines further apart than an FFT share no samples, so reading the gaps would be waste.
        const bool linesOverlap = grid.samplesPerRow / grid.linesPerRow < fftSize;
        for (int row = firstRow; row < lastRow; ++row) {
            float *cells = grid.dB.data() + static_cast<size_t>(row) * grid.columns;
            for (int index = 0; index < grid.linesPerRow; ++index) {
                if (cancelled && cancelled())
                    return false;
                const size_t centre = lineCentre(grid, row, index);
                const size_t start = lineStart(centre, fftSize);
                if (start + fftSize > count) {
                    std::fill(line.begin(), line.end(), -std::numeric_limits<float>::infinity());
                } else if (const std::complex<float> *samples =
                               linesOverlap ? samplesAt(start, taskEnd) : nullptr) {
                    spectrumLineFromSamples(samples, scratch.data(), fft, window.data(), fftSize,
                                            line.data());
                } else {
                    computeSpectrumLine(source, fft, window.data(), fftSize, centre, line.data());
                }
                holdLine(grid, request, line.data(), cells);
            }
        }
        return true;
    }

private:
    SampleSource<std::complex<float>> &source;
    const SpectrumGridRequest &request;
    SpectrumGrid &grid;
    FFT fft;
    std::vector<float> window;
    std::vector<float> line;
    std::vector<std::complex<float>> scratch;
    std::unique_ptr<std::complex<float>[]> block;
    size_t blockStart = 0;
    size_t blockEnd = 0;
    size_t readLength = 0;

    // fftSize samples from start, read in blocks that end no later than end; null if unreadable.
    const std::complex<float> *samplesAt(size_t start, size_t end)
    {
        const size_t fftSize = static_cast<size_t>(request.fftSize);
        if (block && start >= blockStart && start + fftSize <= blockEnd)
            return block.get() + (start - blockStart);

        block.reset();
        const size_t length = std::min(readLength, std::max(end, start + fftSize) - start);
        block = source.getSamples(start, length);
        // A recording placed in a longer collection refuses any read that runs past its end:
        // after a refusal, read one line at a time and grow again as reads succeed.
        readLength = block ? std::min(blockSamples + fftSize, 2 * length) : fftSize;
        blockStart = start;
        blockEnd = block ? start + length : start;
        return block.get();
    }
};

}

SpectrumGrid buildSpectrumGrid(SampleSource<std::complex<float>> &source,
                               const SpectrumGridRequest &request,
                               const std::function<bool()> &cancelled)
{
    SpectrumGrid grid = gridShape(request.sampleRate < 0.0 ? source.rate() : request.sampleRate, request,
                                  false);
    if (grid.rows == 0)
        return grid;

    FFT fft(request.fftSize, FFTW_ESTIMATE);
    const std::vector<float> window = hannWindow(request.fftSize);
    std::vector<float> line(request.fftSize);
    for (int row = 0; row < grid.rows; ++row) {
        float *cells = grid.dB.data() + static_cast<size_t>(row) * grid.columns;
        for (int index = 0; index < grid.linesPerRow; ++index) {
            if (cancelled && cancelled())
                return grid;
            computeSpectrumLine(source, fft, window.data(), request.fftSize,
                                lineCentre(grid, row, index), line.data());
            holdLine(grid, request, line.data(), cells);
        }
    }
    grid.complete = true;
    return grid;
}

SpectrumGrid buildSpectrumGridParallel(SampleSource<std::complex<float>> &source,
                                       const SpectrumGridRequest &request, int threads,
                                       const SpectrumGridRowsDone &rowsDone,
                                       const std::function<bool()> &cancelled,
                                       SpectrumGridLines lines)
{
    SpectrumGrid grid = gridShape(request.sampleRate < 0.0 ? source.rate() : request.sampleRate, request,
                                  lines == SpectrumGridLines::Every);
    if (grid.rows == 0)
        return grid;

    // About four tasks per thread, so threads that finish early take more.
    threads = std::max(1, threads);
    const int rowsPerTask = std::max(1, grid.rows / (threads * 4));
    const int tasks = (grid.rows + rowsPerTask - 1) / rowsPerTask;
    threads = std::min(threads, tasks);
    std::atomic<int> nextTask{0};
    std::atomic<int> rowsFinished{0};
    // An exception cannot leave a std::thread, so a worker that fails stops the others instead.
    std::atomic<bool> failed{false};
    const auto stopped = [&] { return failed.load() || (cancelled && cancelled()); };
    std::mutex reportMutex;
    auto work = [&] {
        try {
            RowWorker worker(source, request, grid);
            for (int task = nextTask++; task < tasks; task = nextTask++) {
                const int firstRow = task * rowsPerTask;
                const int lastRow = std::min(grid.rows, firstRow + rowsPerTask);
                if (!worker.build(firstRow, lastRow, stopped))
                    return;
                std::lock_guard<std::mutex> lock(reportMutex);
                if (stopped())
                    return;
                rowsFinished += lastRow - firstRow;
                if (rowsDone)
                    rowsDone(firstRow, lastRow - firstRow, grid.columns,
                             grid.dB.data() + static_cast<size_t>(firstRow) * grid.columns);
            }
        } catch (...) {
            failed = true;
        }
    };
    std::vector<std::thread> workers;
    try {
        for (int index = 1; index < threads; ++index)
            workers.emplace_back(work);
    } catch (const std::system_error &) {
        // No more threads to be had; the ones started share the work.
    }
    work();
    for (auto &worker : workers)
        worker.join();

    grid.complete = rowsFinished == grid.rows && !stopped();
    return grid;
}
