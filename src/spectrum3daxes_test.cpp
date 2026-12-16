/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrum3daxes.h"
#include "spectrumcamera.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

bool near(double actual, double expected, double tolerance)
{
    return std::abs(actual - expected) <= tolerance;
}

void test_frequency_ticks_are_round_and_placed_along_the_band()
{
    const std::vector<AxisTick> ticks = frequencyTicks(870e6, 930e6, false, 6);

    require(ticks.size() == 7, "a 60 MHz band in six steps did not give seven ticks");
    require(ticks[1].text == "880 MHz", "the second tick was not 880 MHz");
    require(near(ticks[1].fraction, 10.0 / 60.0, 1e-9), "880 MHz was not a sixth of the way along");
}

void test_relative_frequency_ticks_are_signed()
{
    const std::vector<AxisTick> ticks = frequencyTicks(-30.72e6, 30.72e6, true, 6);

    require(ticks.size() == 3 && ticks.front().text == "-20 MHz" && ticks[1].text == "0 MHz"
                && ticks.back().text == "+20 MHz",
            "relative ticks were not -20 MHz, 0 MHz and +20 MHz");
}

void test_time_ticks_show_enough_decimals_to_differ()
{
    const std::vector<AxisTick> ticks = timeTicks(1.540, 1.562, 5);

    require(ticks.size() == 5 && ticks.front().text == "1.540 s" && ticks.back().text == "1.560 s",
            "time ticks were not 1.540 s to 1.560 s in 5 ms steps");
    require(near(ticks[1].fraction, 0.005 / 0.022, 1e-6), "1.545 s was not placed in proportion");
}

void test_power_ticks_climb_from_power_min_to_power_max()
{
    const std::vector<AxisTick> ticks = powerTicks(-110, -78, 4);

    require(ticks.size() == 4 && ticks.front().text == "-110 dB" && ticks.back().text == "-80 dB",
            "power ticks were not -110 dB to -80 dB in 10 dB steps");
    require(near(ticks.front().fraction, 0.0, 1e-9) && near(ticks.back().fraction, 30.0 / 32.0, 1e-9),
            "power ticks were not placed at their height between Power min and Power max");
}

void test_cell_maps_to_its_centre_time_and_frequency()
{
    SpectrumGrid grid;
    grid.rows = 512;
    grid.columns = 1024;
    grid.firstSample = 1000;
    grid.samplesPerRow = 50.0;
    grid.lowestOffsetHz = -500.0;
    grid.highestOffsetHz = 500.0;

    const SpectrumGridAxes axes = spectrumGridAxes(grid, 1000.0, 900e6);

    require(near(axes.timeAtRow(0), 1.025, 1e-12), "row 0 was not at the middle of its 50 samples");
    require(near(axes.frequencyAtColumn(768), 900e6 + 250.48828125, 1e-6),
            "column 768 was not at its bin centre above the centre frequency");
    require(near(axes.firstSeconds, 1.0, 1e-12) && near(axes.lastSeconds, 26.6, 1e-9),
            "the grid's time span was wrong");
}

// A 16 x 16 floor at Power min with a fin at Power max along one column.
std::vector<float> finGrid(int finColumn)
{
    std::vector<float> dB(16 * 16, -100.0f);
    for (int row = 0; row < 16; ++row)
        dB[row * 16 + finColumn] = -20.0f;
    return dB;
}

SpectrumHeightField finField(const std::vector<float> &dB)
{
    return {16, 16, dB.data(), -100, -20, 0.3f};
}

void test_looking_straight_down_picks_the_cell_below()
{
    const std::vector<float> dB = finGrid(8);
    int row = -1;
    int column = -1;

    const bool hit = pickSurfaceCell(finField(dB), {3.5f / 16, 2.0f, 5.5f / 16}, {0, -1, 0}, row, column);

    require(hit && row == 5 && column == 3, "looking down did not pick the floor cell below");
}

void test_looking_down_onto_the_fin_picks_the_fin()
{
    const std::vector<float> dB = finGrid(8);
    int row = -1;
    int column = -1;

    const bool hit = pickSurfaceCell(finField(dB), {8.5f / 16, 2.0f, 0.5f}, {0, -1, 0}, row, column);

    require(hit && column == 8, "looking down onto the fin did not pick it");
}

void test_fin_hides_the_floor_behind_it()
{
    const std::vector<float> dB = finGrid(5);
    int row = -1;
    int column = -1;

    // Low from the left, aimed at the floor at column 12; the fin at column 5 is in the way.
    const QVector3D origin(-1.0f, 0.12f, 0.5f);
    const QVector3D target(12.5f / 16, 0.0f, 0.5f);
    const bool hit = pickSurfaceCell(finField(dB), origin, target - origin, row, column);

    require(hit && (column == 4 || column == 5), "the pick went through the fin");
}

// Two flat 16 x 16 floors at Power min, placed by the given models.
std::vector<PlacedHeightField> placedFloors(const std::vector<float> &dB, QMatrix4x4 first, QMatrix4x4 second)
{
    const SpectrumHeightField field{16, 16, dB.data(), -100, -20, 0.3f};
    return {{field, first}, {field, second}};
}

QMatrix4x4 lifted(float y)
{
    QMatrix4x4 model;
    model.translate(0.0f, y, 0.0f);
    return model;
}

QMatrix4x4 squeezed(float left, float width)
{
    QMatrix4x4 model;
    model.translate(left, 0.0f, 0.0f);
    model.scale(width, 1.0f, 1.0f);
    return model;
}

void test_looking_down_on_a_stack_picks_the_top_layer()
{
    const std::vector<float> dB(16 * 16, -100.0f);
    int surface = -1, row = -1, column = -1;

    const bool hit = pickAcrossSurfaces(placedFloors(dB, lifted(0.38f), lifted(0.0f)), {0.5f, 2.0f, 5.5f / 16},
                                        {0, -1, 0}, surface, row, column);

    require(hit && surface == 0 && row == 5 && column == 8, "looking down on a stack did not pick the top layer");
}

void test_looking_up_at_a_stack_picks_the_bottom_layer()
{
    const std::vector<float> dB(16 * 16, -100.0f);
    int surface = -1, row = -1, column = -1;

    const bool hit = pickAcrossSurfaces(placedFloors(dB, lifted(0.38f), lifted(0.0f)), {0.5f, -1.0f, 5.5f / 16},
                                        {0, 1, 0}, surface, row, column);

    require(hit && surface == 1, "looking up at a stack did not pick the bottom layer");
}

void test_a_ray_through_the_gap_between_surfaces_picks_nothing()
{
    const std::vector<float> dB(16 * 16, -100.0f);
    int surface = -1, row = -1, column = -1;

    const bool hit = pickAcrossSurfaces(placedFloors(dB, squeezed(0.0f, 0.47f), squeezed(0.53f, 0.47f)),
                                        {0.5f, 2.0f, 0.5f}, {0, -1, 0}, surface, row, column);

    require(!hit, "a ray through the gap picked a surface");
}

void test_a_narrow_surface_maps_back_to_its_own_cells()
{
    const std::vector<float> dB(16 * 16, -100.0f);
    int surface = -1, row = -1, column = -1;

    const bool hit = pickAcrossSurfaces(placedFloors(dB, squeezed(0.0f, 0.47f), squeezed(0.53f, 0.47f)),
                                        {0.53f + 0.47f * 3.5f / 16, 2.0f, 9.5f / 16}, {0, -1, 0}, surface, row,
                                        column);

    require(hit && surface == 1 && row == 9 && column == 3,
            "a hit on the right-hand surface did not name its own cell");
}

void test_ray_that_misses_the_surface_picks_nothing()
{
    const std::vector<float> dB = finGrid(8);
    int row = -1;
    int column = -1;

    const bool hit = pickSurfaceCell(finField(dB), {0.5f, 2.0f, 0.5f}, {0, 1, 0}, row, column);
    const bool beside = pickSurfaceCell(finField(dB), {2.0f, 2.0f, 0.5f}, {0, -1, 0}, row, column);

    require(!hit, "a ray pointing away from the surface picked a cell");
    require(!beside, "a ray beside the surface picked a cell");
}

void test_ray_through_the_centre_pixel_passes_through_the_target()
{
    const SpectrumCamera camera;
    QVector3D origin;
    QVector3D direction;

    rayThroughPixel(camera.viewProjection(800.0f / 600.0f), QSizeF(800, 600), QPointF(400, 300),
                    origin, direction);

    const QVector3D toTarget = camera.target - origin;
    const QVector3D along = direction.normalized() * QVector3D::dotProduct(toTarget, direction.normalized());
    require((toTarget - along).length() < 1e-3f, "the centre pixel's ray missed the camera target");
}

void test_pixel_right_of_centre_looks_towards_higher_frequency()
{
    SpectrumCamera camera;
    camera.yawDegrees = 0.0f;
    camera.pitchDegrees = 89.0f;
    QVector3D origin;
    QVector3D direction;

    rayThroughPixel(camera.viewProjection(1.0f), QSizeF(600, 600), QPointF(500, 300), origin,
                    direction);

    const QVector3D ground = origin + direction * (-origin.y() / direction.y());
    require(ground.x() > camera.target.x() + 0.1f, "a pixel right of centre did not look at higher x");
}

void test_hover_text_reads_absolute_frequency_time_and_power()
{
    SpectrumGridAxes axes;
    axes.firstSeconds = 1.0;
    axes.lastSeconds = 2.0;
    axes.lowHz = 899.5e6;
    axes.highHz = 900.5e6;
    axes.rows = 100;
    axes.columns = 1000;

    const QString text = spectrumHoverText(axes, 50, 500, -84.24f, false);

    require(text == "900.000500 MHz   1.505000 s   -84.2 dB", "the hover text was not as expected");
}

void test_hover_text_signs_relative_frequency_and_dashes_silence()
{
    SpectrumGridAxes axes;
    axes.firstSeconds = 0.0;
    axes.lastSeconds = 1.0;
    axes.lowHz = -500.5;
    axes.highHz = 499.5;
    axes.rows = 10;
    axes.columns = 1000;

    const QString text = spectrumHoverText(axes, 0, 750, -std::numeric_limits<float>::infinity(), true);

    require(text == "+0.000250 MHz   0.050000 s   — dB", "relative hover text was not as expected");
}

}

int main()
{
    try {
        test_frequency_ticks_are_round_and_placed_along_the_band();
        test_relative_frequency_ticks_are_signed();
        test_time_ticks_show_enough_decimals_to_differ();
        test_power_ticks_climb_from_power_min_to_power_max();
        test_cell_maps_to_its_centre_time_and_frequency();
        test_looking_straight_down_picks_the_cell_below();
        test_looking_down_onto_the_fin_picks_the_fin();
        test_fin_hides_the_floor_behind_it();
        test_ray_that_misses_the_surface_picks_nothing();
        test_looking_down_on_a_stack_picks_the_top_layer();
        test_looking_up_at_a_stack_picks_the_bottom_layer();
        test_a_ray_through_the_gap_between_surfaces_picks_nothing();
        test_a_narrow_surface_maps_back_to_its_own_cells();
        test_ray_through_the_centre_pixel_passes_through_the_target();
        test_pixel_right_of_centre_looks_towards_higher_frequency();
        test_hover_text_reads_absolute_frequency_time_and_power();
        test_hover_text_signs_relative_frequency_and_dashes_silence();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
