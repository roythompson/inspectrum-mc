/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumwaterfall.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const std::string &message)
{
    if (!condition)
        throw std::runtime_error(message);
}

// Different noise at every sample, so a row taken from the wrong samples cannot match.
class NoiseSource : public SampleSource<std::complex<float>>
{
public:
    explicit NoiseSource(size_t length) : length(length) {}

    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t count) override
    {
        if (start + count > length)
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

    static float unit(uint64_t key)
    {
        uint64_t z = key + 0x9E3779B97F4A7C15ull;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return static_cast<float>(z >> 40) / static_cast<float>(1 << 24) - 0.5f;
    }
};

void test_layout_has_the_grid_builders_rows_and_whole_samples_per_row()
{
    struct Case { size_t window; int fftSize; };
    for (const Case &c : {Case{1400000, 1024}, Case{100000, 1024}, Case{50000, 128},
                          Case{1000, 1024}}) {
        NoiseSource source(c.window);
        SpectrumGridRequest request;
        request.lastSample = c.window;
        request.fftSize = c.fftSize;
        const SpectrumGrid grid = buildSpectrumGrid(source, request);

        const WaterfallLayout layout = waterfallLayout(c.window, c.fftSize, 512);

        const std::string name = std::to_string(c.window) + " samples, FFT " + std::to_string(c.fftSize);
        require(layout.rows == grid.rows, name + ": rows differ from the grid builder's");
        require(layout.samplesPerRow == c.window / static_cast<size_t>(grid.rows),
                name + ": samples per row are not the window over the rows, rounded down");
    }
}

void test_played_end_is_the_row_after_the_last_full_one()
{
    WaterfallLayout layout;
    layout.rows = 512;
    layout.samplesPerRow = 100;

    require(waterfallPlayedEnd(layout, 0) == 0, "at sample 0 a row had played");
    require(waterfallPlayedEnd(layout, 99) == 0, "a part-played row counted as played");
    require(waterfallPlayedEnd(layout, 100) == 1, "row 0 had not played at sample 100");
    require(waterfallPlayedEnd(layout, 12345) == 123, "the played end was not floor(playhead / 100)");
}

void test_steps_keep_only_rows_that_still_belong_to_the_window()
{
    WaterfallLayout layout;
    layout.rows = 10;
    layout.samplesPerRow = 100;
    struct Case {
        const char *name;
        bool haveShown;
        WaterfallRows shown;
        size_t playedEnd;
        WaterfallRows next;
        size_t buildFirst, buildEnd;
        bool keepShown;
    };
    const Case cases[] = {
        {"first frame", false, {}, 25, {15, 25}, 15, 25, false},
        {"first frame near the start", false, {}, 4, {0, 4}, 0, 4, false},
        {"one row on", true, {15, 25}, 26, {16, 26}, 25, 26, true},
        {"several rows on", true, {15, 25}, 31, {21, 31}, 25, 31, true},
        {"filling from the start", true, {0, 4}, 7, {0, 7}, 4, 7, true},
        {"past the start", true, {0, 7}, 13, {3, 13}, 7, 13, true},
        {"nothing new", true, {15, 25}, 25, {15, 25}, 25, 25, true},
        {"a jump past the window", true, {15, 25}, 35, {25, 35}, 25, 35, false},
        {"a step back", true, {15, 25}, 24, {14, 24}, 14, 24, false},
        {"a loop to the start", true, {990, 1000}, 3, {0, 3}, 0, 3, false},
    };
    for (const Case &c : cases) {
        const WaterfallStep step = waterfallStep(layout, c.haveShown ? &c.shown : nullptr, c.playedEnd);

        const std::string name = c.name;
        require(step.next.first == c.next.first && step.next.builtEnd == c.next.builtEnd,
                name + ": wrong window");
        require(step.buildFirst == c.buildFirst && step.buildEnd == c.buildEnd,
                name + ": wrong rows to build");
        require(step.keepShown == c.keepShown, name + ": wrong choice to keep the rows shown");
    }
}

SpectrumGrid buildRows(NoiseSource &source, const WaterfallLayout &layout, size_t firstRow,
                       size_t endRow, const SpectrumGridRequest &base)
{
    const SpectrumGrid grid = buildSpectrumGridParallel(
        source, waterfallRequest(layout, firstRow, endRow, base), 3, {}, {},
        SpectrumGridLines::WithinBudget);
    require(grid.rows == static_cast<int>(endRow - firstRow), "a build had the wrong number of rows");
    require(grid.firstSample == firstRow * layout.samplesPerRow, "a build started at the wrong sample");
    return grid;
}

void test_scrolled_rows_equal_a_fresh_build_of_the_window()
{
    struct Case { const char *name; size_t window; int fftSize; bool sampled; };
    const Case cases[] = {
        {"every line", 50000, 128, false},
        {"sampled rows", 2000000, 128, true},
        {"fewer than 512 rows", 100000, 1024, false},
    };
    // From the start, by small and large steps, a jump, a step back, the end, a loop.
    const size_t playheads[] = {0, 10000, 30000, 30100, 60000, 61000, 200000, 150000,
                                2990000, 3000000, 5000};
    NoiseSource source(3000000);
    for (const Case &c : cases) {
        SpectrumGridRequest base;
        base.fftSize = c.fftSize;
        const WaterfallLayout layout = waterfallLayout(c.window, c.fftSize, 512);
        const size_t rows = static_cast<size_t>(layout.rows);
        WaterfallRows shown;
        bool haveShown = false;
        std::vector<float> cells;
        int columns = 0;

        for (size_t playhead : playheads) {
            const std::string name = std::string(c.name) + " at " + std::to_string(playhead);
            const WaterfallStep step =
                waterfallStep(layout, haveShown ? &shown : nullptr, waterfallPlayedEnd(layout, playhead));
            const SpectrumGrid fresh = buildRows(source, layout, step.next.first, step.next.first + rows, base);
            columns = fresh.columns;
            require(fresh.sampled == c.sampled, name + ": the window was not as sampled as expected");
            std::vector<float> built;
            if (step.buildEnd > step.buildFirst)
                built = buildRows(source, layout, step.buildFirst, step.buildEnd, base).dB;
            if (!haveShown)
                cells.assign(rows * columns, 0.0f);

            applyWaterfallStep(layout, shown, step, columns, built.data(), cells);
            shown = step.next;
            haveShown = true;

            const size_t played = (shown.builtEnd - shown.first) * columns;
            for (size_t index = 0; index < cells.size(); ++index) {
                const float expected = index < played ? fresh.dB[index]
                                                      : -std::numeric_limits<float>::infinity();
                require(cells[index] == expected,
                        name + ": cell " + std::to_string(index) + " differs from a fresh build");
            }
        }
    }
}

} // namespace

int main()
{
    try {
        test_layout_has_the_grid_builders_rows_and_whole_samples_per_row();
        test_played_end_is_the_row_after_the_last_full_one();
        test_steps_keep_only_rows_that_still_belong_to_the_window();
        test_scrolled_rows_equal_a_fresh_build_of_the_window();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
