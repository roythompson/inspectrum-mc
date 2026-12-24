/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumlayout.h"

#include <algorithm>
#include <cmath>

std::vector<SurfacePlacement> surfacePlacements(SpectrumLayout layout, int count, float heightScale)
{
    const int surfaces = layout == SpectrumLayout::Single ? 1 : std::max(1, count);
    std::vector<SurfacePlacement> placements;
    for (int index = 0; index < surfaces; ++index) {
        SurfacePlacement placement;
        if (surfaces > 1 && layout == SpectrumLayout::SideBySide) {
            const float width = (1.0f - sideBySideGap * (surfaces - 1)) / surfaces;
            const float left = index * (width + sideBySideGap);
            placement.model.translate(left, 0.0f, 0.0f);
            placement.model.scale(width, 1.0f, 1.0f);
            placement.boxMin = QVector3D(left, 0.0f, 0.0f);
            placement.boxMax = QVector3D(left + width, heightScale, 1.0f);
        } else if (surfaces > 1 && layout == SpectrumLayout::Stacked) {
            const float bottom = (surfaces - 1 - index) * (heightScale + stackedGap);
            placement.model.translate(0.0f, bottom, 0.0f);
            placement.boxMin = QVector3D(0.0f, bottom, 0.0f);
            placement.boxMax = QVector3D(1.0f, bottom + heightScale, 1.0f);
        } else {
            placement.boxMin = QVector3D(0.0f, 0.0f, 0.0f);
            placement.boxMax = QVector3D(1.0f, heightScale, 1.0f);
        }
        placements.push_back(placement);
    }
    return placements;
}

std::vector<OverlayBand> placeOverlay(const std::vector<FrequencyRange> &ranges, float heightScale,
                                      std::vector<SurfacePlacement> &placements)
{
    placements.resize(ranges.size());
    std::vector<size_t> order;
    for (size_t i = 0; i < ranges.size(); ++i) {
        const auto &range = ranges[i];
        if (std::isfinite(range.highHz - range.lowHz) && range.highHz > range.lowHz)
            order.push_back(i);
    }
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return ranges[a].lowHz < ranges[b].lowHz;
    });

    // Grid ranges already include the entire last bin, so adjacent bands touch.
    std::vector<OverlayBand> bands;
    for (size_t i : order) {
        if (bands.empty() || ranges[i].lowHz > bands.back().range.highHz)
            bands.push_back({ranges[i], {}, {}});
        auto &band = bands.back();
        band.range.highHz = std::max(band.range.highHz, ranges[i].highHz);
        band.surfaces.push_back(i);
    }
    if (bands.empty())
        return bands;

    double totalHz = 0.0;
    for (const auto &band : bands)
        totalHz += band.range.highHz - band.range.lowHz;
    // Compress unobserved spans, keeping the same scale across all measured bands.
    const double gap = std::min(0.035, 0.25 / bands.size());
    const double scale = (1.0 - gap * (bands.size() - 1)) / totalHz;
    double left = 0.0;
    for (auto &band : bands) {
        const double width = (band.range.highHz - band.range.lowHz) * scale;
        band.model.translate(left, 0, 0);
        band.model.scale(width, 1, 1);
        for (size_t i : band.surfaces) {
            const double x = left + (ranges[i].lowHz - band.range.lowHz) * scale;
            const double span = (ranges[i].highHz - ranges[i].lowHz) * scale;
            SurfacePlacement placement;
            placement.model.translate(x, 0, 0);
            placement.model.scale(span, 1, 1);
            placement.boxMin = QVector3D(x, 0, 0);
            placement.boxMax = QVector3D(x + span, heightScale, 1);
            placements[i] = placement;
        }
        left += width + gap;
    }
    return bands;
}

SpectrumAxesParts axesPartsFor(SpectrumLayout layout, int surface, int count, bool eyeOnLeft)
{
    SpectrumAxesParts parts;
    if (layout == SpectrumLayout::Single || count <= 1)
        return parts;
    // Overlay draws axes per band. Individual surfaces still carry markers and annotations.
    if (layout == SpectrumLayout::Overlay)
        return {false, false, PowerScale::None};
    parts.labelBesideSurface = true;
    if (layout == SpectrumLayout::SideBySide) {
        const int nearOuter = eyeOnLeft ? 0 : count - 1;
        const int farOuter = count - 1 - nearOuter;
        parts.time = surface == nearOuter;
        parts.power = surface == farOuter ? PowerScale::Full : PowerScale::None;
    } else {
        const bool bottom = surface == count - 1;
        parts.frequency = bottom;
        parts.time = bottom;
        parts.power = PowerScale::Ends;
        parts.labelAtLayerCorner = true;
    }
    return parts;
}

SpectrumCamera stackedCamera(int count, float heightScale, float aspect)
{
    const auto placements = surfacePlacements(SpectrumLayout::Stacked, count, heightScale);
    const float top = placements.front().boxMax.y();
    SpectrumCamera camera;
    camera.pitchDegrees = stackedPitchDegrees;
    camera.target = QVector3D(0.5f, top / 2, 0.5f);
    // Step back until every corner of the stack is in view, with a little margin.
    for (; camera.distance < 40.0f; camera.distance *= 1.02f) {
        const QMatrix4x4 viewProjection = camera.viewProjection(aspect);
        bool inView = true;
        for (int corner = 0; corner < 8 && inView; ++corner) {
            const QVector3D projected = viewProjection.map(
                QVector3D((corner & 1) ? 1.0f : 0.0f, (corner & 2) ? top : 0.0f, (corner & 4) ? 1.0f : 0.0f));
            inView = std::abs(projected.x()) <= 0.92f && std::abs(projected.y()) <= 0.92f;
        }
        if (inView)
            break;
    }
    camera.farthestDistance = std::max(SpectrumCamera::maximumDistance, 2.0f * camera.distance);
    return camera;
}
