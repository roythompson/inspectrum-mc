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

SpectrumAxesParts axesPartsFor(SpectrumLayout layout, int surface, int count, bool eyeOnLeft)
{
    SpectrumAxesParts parts;
    if (layout == SpectrumLayout::Single || count <= 1)
        return parts;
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
