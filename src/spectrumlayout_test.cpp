/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumlayout.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const std::string &message)
{
    if (!condition)
        throw std::runtime_error(message);
}

bool near(float value, float expected)
{
    return std::abs(value - expected) < 1e-5f;
}

void test_overlay_keeps_one_frequency_scale_across_partial_overlaps_and_gaps()
{
    std::vector<SurfacePlacement> placements;
    const auto bands = placeOverlay({{100, 120}, {20, 40}, {10, 30}, {40, 50}}, 0.3f, placements);
    require(bands.size() == 2 && bands[0].range.lowHz == 10 && bands[0].range.highHz == 50,
            "touching and overlapping channels did not share one band");
    const auto &high = placements[0];
    require(near(placements[2].boxMin.x(), 0) && near(high.boxMax.x(), 1)
                && high.boxMin.x() > placements[3].boxMax.x(), "missing gap or reversed bands");
    require(near(placements[2].boxMax.x(), 1 - high.boxMin.x()), "equal bandwidths had different widths");
    require(near(placements[2].model.map(QVector3D(0.75f, 0, 0)).x(),
                 placements[1].model.map(QVector3D(0.25f, 0, 0)).x()), "25 Hz did not line up");
}

void test_single_places_one_unit_surface_whatever_the_count()
{
    const auto placements = surfacePlacements(SpectrumLayout::Single, 3, 0.3f);

    require(placements.size() == 1, "Single did not place exactly one surface");
    require(placements[0].model.isIdentity(), "Single did not place the surface as today");
    require(placements[0].boxMin == QVector3D(0, 0, 0) && placements[0].boxMax == QVector3D(1, 0.3f, 1),
            "Single's box was not the unit surface at the height scale");
}

void test_side_by_side_splits_the_width_with_gaps()
{
    const auto placements = surfacePlacements(SpectrumLayout::SideBySide, 3, 0.3f);

    require(placements.size() == 3, "side by side did not place one surface per channel");
    const float width = (1.0f - 2 * sideBySideGap) / 3;
    for (int index = 0; index < 3; ++index) {
        const SurfacePlacement &placement = placements[static_cast<size_t>(index)];
        const float left = index * (width + sideBySideGap);
        require(near(placement.boxMin.x(), left) && near(placement.boxMax.x(), left + width),
                "a side-by-side surface was not its share of the width, in channel order");
        require(near(placement.boxMin.z(), 0) && near(placement.boxMax.z(), 1)
                    && near(placement.boxMin.y(), 0) && near(placement.boxMax.y(), 0.3f),
                "a side-by-side surface lost its full depth or height");
        const QVector3D farCorner = placement.model.map(QVector3D(1, 0.3f, 1));
        require(near(farCorner.x(), left + width) && near(farCorner.y(), 0.3f) && near(farCorner.z(), 1),
                "a side-by-side model did not map the unit surface onto its box");
    }
}

void test_stacked_puts_the_first_channel_on_top_with_room_for_peaks()
{
    const auto placements = surfacePlacements(SpectrumLayout::Stacked, 3, 0.3f);

    require(placements.size() == 3, "stacked did not place one layer per channel");
    const float spacing = 0.3f + stackedGap;
    for (int index = 0; index < 3; ++index) {
        const SurfacePlacement &placement = placements[static_cast<size_t>(index)];
        const float bottom = (2 - index) * spacing;
        require(near(placement.boxMin.y(), bottom) && near(placement.boxMax.y(), bottom + 0.3f),
                "a layer was not at its height, first channel on top");
        require(near(placement.boxMin.x(), 0) && near(placement.boxMax.x(), 1),
                "a layer was not full width");
        require(near(placement.model.map(QVector3D(1, 0.3f, 1)).y(), bottom + 0.3f),
                "a layer's model did not lift the unit surface onto its box");
    }
    require(placements[1].boxMax.y() < placements[0].boxMin.y(), "a layer's peaks could reach the layer above");
}

void test_one_channel_in_any_layout_is_placed_as_single()
{
    for (SpectrumLayout layout : {SpectrumLayout::SideBySide, SpectrumLayout::Stacked}) {
        const auto placements = surfacePlacements(layout, 1, 0.3f);
        require(placements.size() == 1 && placements[0].model.isIdentity(),
                "one channel was not placed as in Single");
    }
}

void test_eight_side_by_side_surfaces_fill_the_width_exactly()
{
    const auto placements = surfacePlacements(SpectrumLayout::SideBySide, 8, 0.3f);

    require(placements.size() == 8 && near(placements.front().boxMin.x(), 0)
                && near(placements.back().boxMax.x(), 1),
            "eight surfaces did not span the unit width edge to edge");
}

void test_the_stacked_camera_looks_low_and_frames_every_layer()
{
    // Height 1.0 is the slider's top: eight such layers stand over eight units tall.
    for (float heightScale : {0.3f, 1.0f}) {
        const int count = 8;
        const auto placements = surfacePlacements(SpectrumLayout::Stacked, count, heightScale);

        const SpectrumCamera camera = stackedCamera(count, heightScale, 1.5f);

        require(near(camera.pitchDegrees, stackedPitchDegrees), "the stacked camera was not at 18 degrees");
        require(near(camera.target.y(), placements.front().boxMax.y() / 2),
                "the stacked camera did not aim at mid-height");
        const QMatrix4x4 viewProjection = camera.viewProjection(1.5f);
        for (const SurfacePlacement &placement : placements) {
            for (int corner = 0; corner < 8; ++corner) {
                const QVector3D point((corner & 1) ? placement.boxMax.x() : placement.boxMin.x(),
                                      (corner & 2) ? placement.boxMax.y() : placement.boxMin.y(),
                                      (corner & 4) ? placement.boxMax.z() : placement.boxMin.z());
                const QVector3D projected = viewProjection.map(point);
                require(std::abs(projected.x()) <= 1 && std::abs(projected.y()) <= 1,
                        "a corner of the stack was outside the view");
            }
        }
    }
}

void test_the_wheel_can_pull_back_from_a_tall_stack()
{
    SpectrumCamera camera = stackedCamera(8, 1.0f, 1.5f);
    const float fitted = camera.distance;

    camera.zoom(-2.0f);

    require(camera.distance > fitted, "the wheel could not pull back from the framed stack");
}

void test_two_side_by_side_surfaces_share_the_width_with_one_gap()
{
    const auto placements = surfacePlacements(SpectrumLayout::SideBySide, 2, 0.3f);

    require(placements.size() == 2 && near(placements[0].boxMin.x(), 0) && near(placements[0].boxMax.x(), 0.47f)
                && near(placements[1].boxMin.x(), 0.53f) && near(placements[1].boxMax.x(), 1),
            "two side-by-side surfaces were not 0.47 wide with a 0.06 gap");
}

void test_single_draws_every_axis_with_the_name_in_the_corner()
{
    const SpectrumAxesParts parts = axesPartsFor(SpectrumLayout::Single, 0, 3, true);

    require(parts.frequency && parts.time && parts.power == PowerScale::Full && !parts.labelBesideSurface,
            "Single did not draw today's axes");
}

void test_side_by_side_shares_one_time_axis_and_one_power_scale()
{
    for (bool eyeOnLeft : {true, false}) {
        const int timeSurface = eyeOnLeft ? 0 : 2;
        const int powerSurface = eyeOnLeft ? 2 : 0;
        for (int surface = 0; surface < 3; ++surface) {
            const SpectrumAxesParts parts = axesPartsFor(SpectrumLayout::SideBySide, surface, 3, eyeOnLeft);
            require(parts.frequency && parts.labelBesideSurface && !parts.labelAtLayerCorner,
                    "a side-by-side surface lost its frequency axis or its name under it");
            require(parts.time == (surface == timeSurface),
                    "the time axis was not drawn once, on the outer surface nearest the camera");
            require((parts.power == PowerScale::Full) == (surface == powerSurface)
                        && (parts.power == PowerScale::None) == (surface != powerSurface),
                    "the power scale was not drawn once, on the far outer surface");
        }
    }
}

void test_stacked_puts_frequency_and_time_on_the_bottom_layer_and_power_ends_on_each()
{
    for (int surface = 0; surface < 3; ++surface) {
        const SpectrumAxesParts parts = axesPartsFor(SpectrumLayout::Stacked, surface, 3, true);
        const bool bottom = surface == 2;
        require(parts.frequency == bottom && parts.time == bottom,
                "frequency and time were not drawn on the bottom layer only");
        require(parts.power == PowerScale::Ends && parts.labelBesideSurface && parts.labelAtLayerCorner,
                "a layer lacked its Power min/max ends or its name at its corner");
    }
}

void test_one_surface_in_any_layout_draws_as_single()
{
    for (SpectrumLayout layout : {SpectrumLayout::SideBySide, SpectrumLayout::Stacked}) {
        const SpectrumAxesParts parts = axesPartsFor(layout, 0, 1, false);
        require(parts.frequency && parts.time && parts.power == PowerScale::Full && !parts.labelBesideSurface,
                "one surface did not draw Single's axes");
    }
}

}

int main()
{
    try {
        test_overlay_keeps_one_frequency_scale_across_partial_overlaps_and_gaps();
        test_single_places_one_unit_surface_whatever_the_count();
        test_side_by_side_splits_the_width_with_gaps();
        test_stacked_puts_the_first_channel_on_top_with_room_for_peaks();
        test_one_channel_in_any_layout_is_placed_as_single();
        test_eight_side_by_side_surfaces_fill_the_width_exactly();
        test_the_stacked_camera_looks_low_and_frames_every_layer();
        test_the_wheel_can_pull_back_from_a_tall_stack();
        test_two_side_by_side_surfaces_share_the_width_with_one_gap();
        test_single_draws_every_axis_with_the_name_in_the_corner();
        test_side_by_side_shares_one_time_axis_and_one_power_scale();
        test_stacked_puts_frequency_and_time_on_the_bottom_layer_and_power_ends_on_each();
        test_one_surface_in_any_layout_draws_as_single();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
