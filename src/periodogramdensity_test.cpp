/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "periodogramdensity.h"
#include "spectrogramcolormap.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

bool near(double value, double expected, double tolerance = 1e-4)
{
    return std::abs(value - expected) <= tolerance;
}

float columnSum(const PeriodogramDensity &density, int column)
{
    float sum = 0.0f;
    for (int row = 0; row < PeriodogramDensity::rows(); ++row)
        sum += density.hits(column, row);
    return sum;
}

// Where the colour map puts a colour, or -1 if it isn't one of its 256.
int colormapIndex(const std::array<QRgb, 256> &colormap, QRgb pixel)
{
    for (int index = 0; index < 256; ++index) {
        if (qRed(colormap[index]) == qRed(pixel) && qGreen(colormap[index]) == qGreen(pixel)
            && qBlue(colormap[index]) == qBlue(pixel))
            return index;
    }
    return -1;
}

void test_one_fft_adds_one_hit_per_column_in_the_row_of_its_power()
{
    PeriodogramDensity density;
    density.reset(3, -100.0f, -20.0f);
    // 80 dB over 256 rows: -100 is row 0, -60 row 128, -20.4 row 254.
    const float power[] = {-100.0f, -60.0f, -20.4f};

    density.add(power);

    require(density.hits(0, 0) == 1.0f, "-100 dB is in the bottom row");
    require(density.hits(1, 128) == 1.0f, "-60 dB is in the middle row");
    require(density.hits(2, 254) == 1.0f, "-20.4 dB is two rows below the top");
    for (int column = 0; column < 3; ++column)
        require(columnSum(density, column) == 1.0f, "one hit per column, nowhere else");
    require(density.total() == 1.0, "every column has had one hit");
}

void test_powers_outside_the_range_land_in_the_edge_rows()
{
    PeriodogramDensity density;
    density.reset(5, -100.0f, -20.0f);
    const float power[] = {-150.0f, 10.0f, -20.0f, -std::numeric_limits<float>::infinity(),
                           std::numeric_limits<float>::infinity()};

    density.add(power);

    require(density.hits(0, 0) == 1.0f, "below the range goes to the bottom row");
    require(density.hits(1, 255) == 1.0f, "above the range goes to the top row");
    require(density.hits(2, 255) == 1.0f, "power max itself is in the top row");
    require(density.hits(3, 0) == 1.0f, "no power at all goes to the bottom row");
    require(density.hits(4, 255) == 1.0f, "an overflowing power goes to the top row");
}

void test_hits_halve_every_half_life()
{
    PeriodogramDensity density;
    density.reset(2, -100.0f, -20.0f);
    const float power[] = {-60.0f, -30.0f};
    for (int fft = 0; fft < 8; ++fft)
        density.add(power);

    density.fade(1.0, 1.0);
    const float afterOne = density.hits(0, 128);
    density.fade(1.0, 1.0);

    require(near(afterOne, 4.0), "one half-life leaves half the hits");
    require(near(density.hits(0, 128), 2.0), "two half-lives leave a quarter");
    require(near(density.total(), 2.0), "the total fades with the hits");
}

void test_fading_follows_the_half_life_not_the_number_of_steps()
{
    PeriodogramDensity density;
    density.reset(1, -100.0f, -20.0f);
    const float power[] = {-60.0f};
    for (int fft = 0; fft < 8; ++fft)
        density.add(power);

    for (int step = 0; step < 30; ++step)
        density.fade(0.1, 3.0);

    require(near(density.hits(0, 128), 4.0), "thirty steps of 0.1 s are one 3 s half-life");
}

void test_clearing_or_reshaping_empties_the_grid()
{
    PeriodogramDensity cleared;
    cleared.reset(2, -100.0f, -20.0f);
    PeriodogramDensity reshaped;
    reshaped.reset(2, -100.0f, -20.0f);
    const float power[] = {-60.0f, -30.0f};
    cleared.add(power);
    reshaped.add(power);

    cleared.clear();
    reshaped.reset(3, -90.0f, -10.0f);

    require(cleared.empty() && cleared.columns() == 2, "clearing keeps the shape");
    require(cleared.hits(0, 128) == 0.0f && cleared.total() == 0.0, "clearing drops the hits");
    require(reshaped.empty() && reshaped.columns() == 3, "a new shape starts empty");
    for (int column = 0; column < 3; ++column)
        require(columnSum(reshaped, column) == 0.0f, "a new shape holds no hits");
}

void test_merging_adds_the_other_grids_hits()
{
    PeriodogramDensity density;
    density.reset(2, -100.0f, -20.0f);
    PeriodogramDensity other;
    other.reset(2, -100.0f, -20.0f);
    const float low[] = {-60.0f, -60.0f};
    const float high[] = {-30.0f, -30.0f};
    density.add(low);
    other.add(low);
    other.add(high);

    density.merge(other);

    require(density.hits(0, 128) == 2.0f, "hits in the same cell add");
    require(density.hits(1, 224) == 1.0f, "hits only the other grid had arrive");
    require(density.total() == 3.0, "totals add");
}

void test_the_image_puts_power_max_at_the_top_and_leaves_empty_cells_clear()
{
    PeriodogramDensity density;
    density.reset(2, -100.0f, -20.0f);
    const float power[] = {-20.0f, -100.0f};
    density.add(power);

    const QImage image = density.image(QColor());

    require(image.width() == 2 && image.height() == 256, "one pixel per cell");
    require(qAlpha(image.pixel(0, 0)) == 255, "power max is drawn in the top row");
    require(qAlpha(image.pixel(1, 255)) == 255, "power min is drawn in the bottom row");
    require(qAlpha(image.pixel(0, 255)) == 0 && qAlpha(image.pixel(1, 0)) == 0,
            "cells with no hits are transparent");
}

void test_the_image_colours_come_from_the_spectrogram_colour_map_brighter_with_more_hits()
{
    const QColor tint("#ff6e40");
    PeriodogramDensity density;
    density.reset(2, -100.0f, -20.0f);
    const float common[] = {-60.0f, -60.0f};
    const float rare[] = {-60.0f, -30.0f};
    for (int fft = 0; fft < 999; ++fft)
        density.add(common);
    density.add(rare);

    const QImage image = density.image(tint);
    const auto colormap = spectrogramColormap(tint);
    const int often = colormapIndex(colormap, image.pixel(0, 255 - 128));
    const int once = colormapIndex(colormap, image.pixel(1, 255 - 224));

    require(often >= 0 && once >= 0, "every lit cell takes a colour from the tinted map");
    require(often < once, "a cell hit more often is brighter (nearer the map's bright end)");
    require(once < 255, "a cell hit once in a thousand is still lit");
    require(qAlpha(image.pixel(1, 255 - 224)) == 255, "a cell hit once is not see-through");
}

void test_a_cell_hit_once_is_visible_however_many_hits_the_reference_holds()
{
    PeriodogramDensity density;
    density.reset(1, -100.0f, 0.0f);
    const float power[] = {-50.0f};
    density.add(power);
    const auto colormap = spectrogramColormap(QColor());
    const auto levelOf = [&colormap](const QImage &image) {
        return 255 - colormapIndex(colormap, image.pixel(0, 255 - 128));
    };

    const int once = levelOf(density.image(QColor(), 1e6));
    density.fade(1.0, 1.0);
    const int half = levelOf(density.image(QColor(), 1e6));
    density.fade(20.0, 1.0);
    const QImage gone = density.image(QColor(), 1e6);

    require(once >= 64, "a cell hit once among a million was dimmer than a quarter of the map");
    require(0 < half && half < once, "a hit faded to half was not dimmer but still lit");
    require(qAlpha(gone.pixel(0, 255 - 128)) == 0, "a hit faded away was still drawn");
}

void test_a_zero_half_life_empties_the_grid_but_no_time_keeps_it()
{
    PeriodogramDensity density;
    density.reset(2, -100.0f, 0.0f);
    const float power[] = {-50.0f, -20.0f};
    density.add(power);

    density.fade(0.0, 0.0);
    const double afterNoTime = density.total();
    density.fade(0.1, 0.0);

    require(afterNoTime == 1.0, "no time passing faded the grid");
    require(density.total() == 0.0 && density.hits(0, 128) == 0.0f && density.columns() == 2,
            "a zero half-life did not empty the grid");
}

void test_every_fft_start_the_playhead_passed_is_counted()
{
    const auto frame = periodogramDensityStarts(1000, 3100, 512, 100);

    const std::vector<std::size_t> expected{1024, 1536, 2048, 2560, 3072};
    require(frame.starts == expected, "every multiple of the FFT size from the last playhead to this one");
    require(frame.passed == 5 && frame.sampling == 1, "nothing is left out within the budget");
}

void test_a_start_on_the_last_playhead_counts_and_one_on_this_playhead_does_not()
{
    const auto frame = periodogramDensityStarts(1024, 2048, 512, 100);

    const std::vector<std::size_t> expected{1024, 1536};
    require(frame.starts == expected, "the range includes its first sample and not its last");
}

void test_above_the_budget_an_even_spread_of_exactly_the_budget_is_counted()
{
    const auto frame = periodogramDensityStarts(0, 512 * 10, 512, 4);

    require(frame.starts.size() == 4, "exactly the budget");
    require(frame.passed == 10, "the FFTs passed are still reported");
    require(frame.sampling == 3, "10 passed in a budget of 4 is 1 in 3");
    for (std::size_t index = 0; index < frame.starts.size(); ++index)
        require(frame.starts[index] % 512 == 0 && frame.starts[index] < 512 * 10,
                "each counted FFT is one the playhead passed");
    for (std::size_t index = 1; index < frame.starts.size(); ++index) {
        const std::size_t gap = (frame.starts[index] - frame.starts[index - 1]) / 512;
        require(gap == 2 || gap == 3, "spread evenly, two or three FFTs apart");
    }
    require(frame.starts.back() >= 512 * (10 - 3), "the spread reaches the last FFTs passed");
}

void test_the_note_rounds_up_only_past_an_exact_multiple()
{
    const auto exact = periodogramDensityStarts(0, 512 * 8, 512, 4);
    const auto over = periodogramDensityStarts(0, 512 * 9, 512, 4);

    require(exact.sampling == 2, "8 passed in a budget of 4 is 1 in 2");
    require(over.sampling == 3, "9 passed in a budget of 4 is 1 in 3");
}

void test_with_a_reference_the_image_fades_when_no_ffts_arrive()
{
    PeriodogramDensity density;
    density.reset(1, -100.0f, -20.0f);
    const float power[] = {-60.0f};
    for (int fft = 0; fft < 1000; ++fft)
        density.add(power);
    const double reference = density.total();
    const auto colormap = spectrogramColormap(QColor());
    const int before = colormapIndex(colormap, density.image(QColor(), reference).pixel(0, 255 - 128));

    density.fade(5.0, 1.0);
    const int after = colormapIndex(colormap, density.image(QColor(), reference).pixel(0, 255 - 128));

    require(before >= 0 && after > before, "five half-lives with no FFTs left the cell as bright");
}

void test_a_playhead_that_did_not_move_forward_adds_nothing()
{
    const auto still = periodogramDensityStarts(2048, 2048, 512, 100);
    const auto back = periodogramDensityStarts(4096, 1024, 512, 100);

    require(still.starts.empty() && still.passed == 0, "no movement, no FFTs");
    require(back.starts.empty() && back.passed == 0, "a jump back adds no FFTs");
}

}

int main()
{
    try {
        test_one_fft_adds_one_hit_per_column_in_the_row_of_its_power();
        test_powers_outside_the_range_land_in_the_edge_rows();
        test_hits_halve_every_half_life();
        test_fading_follows_the_half_life_not_the_number_of_steps();
        test_clearing_or_reshaping_empties_the_grid();
        test_merging_adds_the_other_grids_hits();
        test_the_image_puts_power_max_at_the_top_and_leaves_empty_cells_clear();
        test_the_image_colours_come_from_the_spectrogram_colour_map_brighter_with_more_hits();
        test_a_cell_hit_once_is_visible_however_many_hits_the_reference_holds();
        test_a_zero_half_life_empties_the_grid_but_no_time_keeps_it();
        test_every_fft_start_the_playhead_passed_is_counted();
        test_a_start_on_the_last_playhead_counts_and_one_on_this_playhead_does_not();
        test_above_the_budget_an_even_spread_of_exactly_the_budget_is_counted();
        test_a_playhead_that_did_not_move_forward_adds_nothing();
        test_the_note_rounds_up_only_past_an_exact_multiple();
        test_with_a_reference_the_image_fades_when_no_ffts_arrive();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
