/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumgrid.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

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
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
