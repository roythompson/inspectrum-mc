/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumgrid.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

// A unit tone at +250 Hz (1000 Hz sample rate). With a burst period, it sounds
// only in [burstStart, burstStart + burstLength) of every period.
class ToneSource : public SampleSource<std::complex<float>>
{
public:
    explicit ToneSource(size_t length = 200000) : length(length) {}
    ToneSource(size_t period, size_t burstStart, size_t burstLength)
        : length(200000), period(period), burstStart(burstStart), burstLength(burstLength) {}

    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t count) override
    {
        if (start + count > length)
            return nullptr;
        std::unique_ptr<std::complex<float>[]> samples(new std::complex<float>[count]());
        for (size_t index = 0; index < count; ++index) {
            const size_t sample = start + index;
            const size_t phase = period ? sample % period : 0;
            if (period == 0 || (phase >= burstStart && phase < burstStart + burstLength))
                samples[index] = std::polar(1.0f, static_cast<float>(
                    M_PI / 2.0 * static_cast<double>(sample % 4)));
        }
        return samples;
    }
    size_t count() override { return length; }
    double rate() override { return 1000.0; }
    float relativeBandwidth() override { return 1.0f; }

private:
    size_t length;
    size_t period = 0;
    size_t burstStart = 0;
    size_t burstLength = 0;
};

float loudestIn(const SpectrumGrid &grid, int row)
{
    const float *line = grid.dB.data() + static_cast<size_t>(row) * grid.columns;
    return *std::max_element(line, line + grid.columns);
}

int loudestColumn(const SpectrumGrid &grid, int row)
{
    const float *line = grid.dB.data() + static_cast<size_t>(row) * grid.columns;
    return static_cast<int>(std::max_element(line, line + grid.columns) - line);
}

void test_tone_lands_in_its_column()
{
    ToneSource tone;
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 64 * 512;
    request.fftSize = 1024;

    const SpectrumGrid grid = buildSpectrumGrid(tone, request);

    // +250 Hz of a 1000 Hz complex band is bin 768 of 1024.
    require(grid.columns == 1024, "a 1024-point FFT did not give 1024 columns");
    require(loudestColumn(grid, 10) == 768, "the tone was not in the +250 Hz column");
    require(std::abs(loudestIn(grid, 10) - -6.02f) < 0.1f, "the tone did not read -6.02 dB");
}

void test_each_row_holds_the_loudest_of_its_lines()
{
    // Rows of 2048 samples hold four half-overlapping 1024-point FFTs, centred
    // at +256, +768, +1280 and +1792. Only the third hears the whole burst.
    ToneSource burst(2048, 768, 1024);
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 16 * 2048;
    request.fftSize = 1024;
    request.maxRows = 16;

    const SpectrumGrid grid = buildSpectrumGrid(burst, request);

    require(grid.rows == 16 && grid.linesPerRow == 4, "rows did not hold four lines each");
    require(!grid.sampled, "a grid within the budget was marked sampled");
    for (int row = 0; row < grid.rows; ++row)
        require(std::abs(loudestIn(grid, row) - -6.02f) < 0.1f,
                "a row did not hold its loudest line");
}

void test_over_budget_grid_is_sampled_with_the_same_shape()
{
    ToneSource tone;
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 100 * 2048;
    request.fftSize = 1024;
    request.maxRows = 100;
    request.lineBudget = 200;

    const SpectrumGrid grid = buildSpectrumGrid(tone, request);

    require(grid.sampled, "a grid needing 400 lines under a 200 budget was not sampled");
    require(grid.linesPerRow == 2, "the sampled grid did not spread the budget over its rows");
    require(grid.rows == 100, "sampling changed the row count");
    require(std::abs(grid.samplesPerRow - 2048.0) < 1e-9, "sampling changed the row extent");
}

void test_short_range_is_not_oversampled()
{
    ToneSource tone;
    SpectrumGridRequest request;
    request.firstSample = 1000;
    request.lastSample = 1000 + 8 * 512;
    request.fftSize = 1024;

    const SpectrumGrid grid = buildSpectrumGrid(tone, request);

    require(grid.rows == 8, "a range of eight half-FFT steps did not give eight rows");
    require(grid.firstSample == 1000, "the grid did not start at the requested sample");
    require(std::abs(grid.samplesPerRow - 512.0) < 1e-9, "the row extent was wrong");
}

void test_complex_frequency_extent_spans_the_band()
{
    ToneSource tone;
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 8192;
    request.fftSize = 1024;

    const SpectrumGrid grid = buildSpectrumGrid(tone, request);

    require(std::abs(grid.lowestOffsetHz - -500.0) < 1e-9
            && std::abs(grid.highestOffsetHz - 500.0) < 1e-9,
            "a complex grid did not span -500 to +500 Hz");
}

void test_real_signal_keeps_the_upper_half()
{
    ToneSource tone;
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 8192;
    request.fftSize = 1024;
    request.realSignal = true;

    const SpectrumGrid grid = buildSpectrumGrid(tone, request);

    require(grid.columns == 512, "a real signal did not keep half the bins");
    require(std::abs(grid.lowestOffsetHz) < 1e-9 && std::abs(grid.highestOffsetHz - 500.0) < 1e-9,
            "a real grid did not span 0 to +500 Hz");
    require(loudestColumn(grid, 2) == 256, "the tone was not at +250 Hz in the upper half");
}

void test_wide_fft_holds_the_loudest_of_adjacent_bins()
{
    ToneSource tone;
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 64 * 2048;
    request.fftSize = 4096;
    request.maxColumns = 1024;

    const SpectrumGrid grid = buildSpectrumGrid(tone, request);

    // Bin 3072 of 4096 is +250 Hz; it falls in column 768 of 1024.
    require(grid.columns == 1024 && grid.binsPerColumn == 4, "4096 bins were not folded to 1024");
    require(loudestColumn(grid, 5) == 768, "the folded tone was not in column 768");
    require(std::abs(loudestIn(grid, 5) - -6.02f) < 0.1f, "folding lost the tone's power");
}

void test_rows_past_the_recording_read_minus_infinity()
{
    ToneSource tone(10000);
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 40 * 512;
    request.fftSize = 1024;

    const SpectrumGrid grid = buildSpectrumGrid(tone, request);

    require(std::isinf(loudestIn(grid, grid.rows - 1)) && loudestIn(grid, grid.rows - 1) < 0,
            "a row past the end of the recording was not minus infinity");
    require(std::abs(loudestIn(grid, 2) - -6.02f) < 0.1f, "a row inside the recording was lost");
}

void test_cancelled_build_reports_incomplete()
{
    ToneSource tone;
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 64 * 512;
    request.fftSize = 1024;

    const SpectrumGrid grid = buildSpectrumGrid(tone, request, [] { return true; });

    require(!grid.complete, "a cancelled build was reported complete");
}

// Deterministic noise: each sample depends only on its index, so any read order gives the same data.
class NoiseSource : public SampleSource<std::complex<float>>
{
public:
    explicit NoiseSource(size_t length) : NoiseSource(length, 0, length) {}
    // Readable only in [readableFrom, readableTo), as a recording placed in a longer collection is.
    NoiseSource(size_t length, size_t readableFrom, size_t readableTo)
        : length(length), readableFrom(readableFrom), readableTo(readableTo) {}

    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t count) override
    {
        if (start < readableFrom || start + count > readableTo)
            return nullptr;
        std::unique_ptr<std::complex<float>[]> samples(new std::complex<float>[count]);
        for (size_t index = 0; index < count; ++index)
            samples[index] = {unit(2 * (start + index)), unit(2 * (start + index) + 1)};
        return samples;
    }
    size_t count() override { return length; }
    double rate() override { return 1000.0; }
    float relativeBandwidth() override { return 1.0f; }

private:
    size_t length;
    size_t readableFrom;
    size_t readableTo;

    static float unit(uint64_t key)
    {
        uint64_t z = key + 0x9E3779B97F4A7C15ull;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return static_cast<float>(z >> 40) / static_cast<float>(1 << 24) - 0.5f;
    }
};

// Wraps a source to record, from any thread, which threads read it and the reads that returned samples.
class ObservedSource : public SampleSource<std::complex<float>>
{
public:
    explicit ObservedSource(SampleSource<std::complex<float>> &inner, int delayMilliseconds = 0)
        : inner(inner), delayMilliseconds(delayMilliseconds) {}

    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t count) override
    {
        if (delayMilliseconds > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(delayMilliseconds));
        auto samples = inner.getSamples(start, count);
        std::lock_guard<std::mutex> lock(mutex);
        threads.insert(std::this_thread::get_id());
        if (samples) {
            samplesRead += count;
            ++reads;
        }
        return samples;
    }
    size_t count() override { return inner.count(); }
    double rate() override { return inner.rate(); }
    float relativeBandwidth() override { return 1.0f; }

    std::mutex mutex;
    std::set<std::thread::id> threads;
    size_t samplesRead = 0;
    int reads = 0;

private:
    SampleSource<std::complex<float>> &inner;
    int delayMilliseconds;
};

SpectrumGrid serialEveryLine(SampleSource<std::complex<float>> &source, SpectrumGridRequest request)
{
    request.lineBudget = std::numeric_limits<int>::max();
    return buildSpectrumGrid(source, request);
}

bool sameGrid(const SpectrumGrid &a, const SpectrumGrid &b)
{
    return a.rows == b.rows && a.columns == b.columns && a.firstSample == b.firstSample
        && a.samplesPerRow == b.samplesPerRow && a.linesPerRow == b.linesPerRow
        && a.binsPerColumn == b.binsPerColumn && a.lowestOffsetHz == b.lowestOffsetHz
        && a.highestOffsetHz == b.highestOffsetHz && a.sampled == b.sampled
        && a.complete == b.complete && a.dB == b.dB;
}

struct EqualityCase
{
    const char *name;
    size_t sourceLength;
    SpectrumGridRequest request;
};

void test_parallel_grid_equals_the_serial_grid_cell_for_cell()
{
    std::vector<EqualityCase> cases;
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 200000;
    request.fftSize = 128;
    cases.push_back({"complex noise", 200000, request});
    request.realSignal = true;
    cases.push_back({"real signal", 200000, request});
    request.realSignal = false;
    request.fftSize = 4096;
    request.maxColumns = 1024;
    cases.push_back({"4096 bins held to 1024 columns", 200000, request});
    request.fftSize = 128;
    request.maxColumns = 1024;
    request.firstSample = 150000;
    request.lastSample = 260000;
    cases.push_back({"range past the end", 200000, request});
    request.firstSample = 1000;
    request.lastSample = 201000;
    request.maxRows = 37;
    cases.push_back({"rows not a multiple of the task size", 250000, request});
    request.firstSample = 5000;
    request.lastSample = 5064;
    request.maxRows = 512;
    cases.push_back({"a single row", 200000, request});
    request.firstSample = 0;
    request.lastSample = 3000000;
    request.fftSize = 1024;
    request.maxRows = 2;
    cases.push_back({"rows longer than one read block", 3000000, request});
    request.firstSample = 777;
    request.fftSize = 128;
    cases.push_back({"blocks that do not start on a line", 3000000, request});

    for (const EqualityCase &equality : cases) {
        NoiseSource noise(equality.sourceLength);
        const SpectrumGrid serial = serialEveryLine(noise, equality.request);
        for (int threads : {1, 3, 8}) {
            const SpectrumGrid parallel = buildSpectrumGridParallel(noise, equality.request, threads);
            if (!sameGrid(parallel, serial)) {
                std::cerr << equality.name << " at " << threads << " threads" << std::endl;
                require(false, "the parallel grid differed from the serial grid");
            }
        }
    }

    // The last cases only test block boundaries if a row spans more than one read.
    NoiseSource noise(3000000);
    ObservedSource observed(noise);
    buildSpectrumGridParallel(observed, cases.back().request, 1);
    require(observed.reads > cases.back().request.maxRows, "no row needed more than one read");
}

void test_parallel_preview_equals_the_serial_sampled_grid()
{
    NoiseSource noise(3000000);
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 3000000;
    request.fftSize = 128;
    request.lineBudget = 2000;
    const SpectrumGrid serial = buildSpectrumGrid(noise, request);
    require(serial.sampled, "the serial grid was not over its budget");

    const SpectrumGrid parallel = buildSpectrumGridParallel(noise, request, 4, {}, {},
                                                            SpectrumGridLines::WithinBudget);

    require(sameGrid(parallel, serial), "the parallel preview differed from the serial sampled grid");
}

void test_a_sampled_preview_reads_only_its_lines()
{
    NoiseSource noise(3000000);
    ObservedSource observed(noise);
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 3000000;
    request.fftSize = 128;
    request.lineBudget = 2000;

    const SpectrumGrid preview = buildSpectrumGridParallel(observed, request, 4, {}, {},
                                                           SpectrumGridLines::WithinBudget);

    const size_t lines = static_cast<size_t>(preview.rows) * preview.linesPerRow;
    require(preview.sampled && lines <= 2000, "the preview was not held to its budget");
    require(observed.samplesRead <= lines * 128 * 11 / 10, "the preview read samples between its lines");
}

void test_burst_in_one_line_per_row_shows_in_every_row()
{
    // The tone sounds for the first 64 samples of every 4096, which is one row of 64 lines.
    ToneSource bursts(4096, 0, 64);
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 16 * 4096;
    request.fftSize = 128;
    request.maxRows = 16;
    request.lineBudget = 16 * 2;

    const SpectrumGrid sampled = buildSpectrumGridParallel(bursts, request, 4, {}, {},
                                                           SpectrumGridLines::WithinBudget);
    const SpectrumGrid full = buildSpectrumGridParallel(bursts, request, 4);

    require(sampled.sampled && loudestIn(sampled, 0) < -100.0f, "the sampled grid did not miss the burst");
    require(full.complete && full.rows == 16, "the full grid did not build 16 rows");
    for (int row = 0; row < full.rows; ++row)
        require(loudestIn(full, row) > -30.0f, "a row of the full grid missed its burst");
}

void test_work_is_spread_across_threads()
{
    NoiseSource noise(64 * 4096);
    ObservedSource observed(noise, 1);
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 64 * 4096;
    request.fftSize = 128;
    request.maxRows = 64;

    buildSpectrumGridParallel(observed, request, 4);

    require(observed.threads.size() >= 2, "every read came from one thread");
}

void test_each_sample_is_read_about_once()
{
    NoiseSource noise(64 * 4096);
    ObservedSource observed(noise);
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 64 * 4096;
    request.fftSize = 128;
    request.maxRows = 64;
    const size_t range = request.lastSample - request.firstSample;

    buildSpectrumGridParallel(observed, request, 4);

    require(observed.samplesRead >= range, "the builder did not read the whole range");
    // Reading per line would read every sample twice, since the lines overlap by half.
    require(observed.samplesRead <= range * 11 / 10 + 2 * 128 * 64,
            "the builder read far more samples than the range");
}

void test_every_row_is_reported_once_with_its_final_cells()
{
    NoiseSource noise(200000);
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 200000;
    request.fftSize = 128;
    std::mutex mutex;
    std::vector<int> timesReported(512, 0);
    std::vector<float> reportedCells(static_cast<size_t>(512) * 1024, 0.0f);

    const SpectrumGrid grid = buildSpectrumGridParallel(
        noise, request, 4, [&](int firstRow, int rowCount, int columns, const float *cells) {
            std::lock_guard<std::mutex> lock(mutex);
            for (int row = firstRow; row < firstRow + rowCount; ++row)
                ++timesReported[row];
            std::copy(cells, cells + static_cast<size_t>(rowCount) * columns,
                      reportedCells.begin() + static_cast<size_t>(firstRow) * columns);
        });

    require(grid.complete && grid.rows == 512, "the build did not finish 512 rows");
    require(std::all_of(timesReported.begin(), timesReported.end(), [](int times) { return times == 1; }),
            "a row was reported other than exactly once");
    require(std::equal(grid.dB.begin(), grid.dB.end(), reportedCells.begin()),
            "the reported cells differed from the finished grid");
}

void test_cancelling_stops_the_build_promptly()
{
    NoiseSource noise(3000000);
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 3000000;
    request.fftSize = 1024;
    std::atomic<bool> cancelled{false};
    std::atomic<int> reports{0};
    std::chrono::steady_clock::time_point cancelledAt;

    const SpectrumGrid grid = buildSpectrumGridParallel(
        noise, request, 4,
        [&](int, int, int, const float *) {
            if (reports++ == 0) {
                cancelledAt = std::chrono::steady_clock::now();
                cancelled = true;
            }
        },
        [&] { return cancelled.load(); });
    const auto stoppedAfter = std::chrono::steady_clock::now() - cancelledAt;

    require(!grid.complete, "a cancelled build was reported complete");
    require(reports == 1, "rows were reported after the build was cancelled");
    require(stoppedAfter < std::chrono::milliseconds(100), "the build ran on for 100 ms after cancelling");
}

void test_a_recording_inside_a_longer_timeline_is_still_read_in_blocks()
{
    // A collection places a recording in [1.5M, 4.2M) of a 6M-sample timeline.
    NoiseSource noise(6000000, 1500000, 4200000);
    ObservedSource observed(noise);
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 6000000;
    request.fftSize = 128;
    const SpectrumGrid serial = serialEveryLine(noise, request);

    const SpectrumGrid parallel = buildSpectrumGridParallel(observed, request, 4);

    require(sameGrid(parallel, serial), "the parallel grid differed from the serial grid");
    require(observed.reads < 1000, "lines near the recording's ends were read one at a time");
}

class ThrowingSource : public NoiseSource
{
public:
    ThrowingSource() : NoiseSource(3000000) {}
    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t count) override
    {
        if (start > 2000000)
            throw std::bad_alloc();
        return NoiseSource::getSamples(start, count);
    }
};

void test_a_read_that_throws_leaves_the_grid_incomplete()
{
    ThrowingSource throwing;
    SpectrumGridRequest request;
    request.firstSample = 0;
    request.lastSample = 3000000;
    request.fftSize = 128;

    const SpectrumGrid grid = buildSpectrumGridParallel(throwing, request, 4);

    require(!grid.complete, "a build whose reads threw was reported complete");
}

}

int main()
{
    try {
        test_tone_lands_in_its_column();
        test_each_row_holds_the_loudest_of_its_lines();
        test_over_budget_grid_is_sampled_with_the_same_shape();
        test_short_range_is_not_oversampled();
        test_complex_frequency_extent_spans_the_band();
        test_real_signal_keeps_the_upper_half();
        test_wide_fft_holds_the_loudest_of_adjacent_bins();
        test_rows_past_the_recording_read_minus_infinity();
        test_cancelled_build_reports_incomplete();
        test_parallel_grid_equals_the_serial_grid_cell_for_cell();
        test_parallel_preview_equals_the_serial_sampled_grid();
        test_a_sampled_preview_reads_only_its_lines();
        test_burst_in_one_line_per_row_shows_in_every_row();
        test_work_is_spread_across_threads();
        test_each_sample_is_read_about_once();
        test_every_row_is_reported_once_with_its_final_cells();
        test_cancelling_stops_the_build_promptly();
        test_a_recording_inside_a_longer_timeline_is_still_read_in_blocks();
        test_a_read_that_throws_leaves_the_grid_incomplete();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
