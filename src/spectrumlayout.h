/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QMatrix4x4>
#include <QVector3D>
#include <vector>

#include "spectrumcamera.h"

// How the 3D panel arranges the channels it shows.
enum class SpectrumLayout { Single, SideBySide, Stacked, Overlay };

// Side by side: the space between neighbouring surfaces, as a fraction of the unit width.
constexpr float sideBySideGap = 0.06f;
// Stacked: the space between one layer's Power max and the next layer up.
constexpr float stackedGap = 0.08f;
constexpr float stackedPitchDegrees = 18.0f;

// Where one surface sits: its model matrix maps the unit surface (x frequency, z time, y height up
// to the height scale) into the scene, and box is the space it can fill there.
struct SurfacePlacement
{
    QMatrix4x4 model;
    QVector3D boxMin;
    QVector3D boxMax;
};

// One placement per surface, first channel leftmost or on top. Single always places one.
std::vector<SurfacePlacement> surfacePlacements(SpectrumLayout layout, int count, float heightScale);

struct FrequencyRange
{
    double lowHz;
    double highHz;
};

// One shared axis per contiguous band. Surface indices stay in channel order in the view.
struct OverlayBand
{
    FrequencyRange range;
    std::vector<size_t> surfaces;
    QMatrix4x4 model;
};

std::vector<OverlayBand> placeOverlay(const std::vector<FrequencyRange> &ranges, float heightScale,
                                      std::vector<SurfacePlacement> &placements);

// Which axes one surface draws, so that surfaces that line up share them.
enum class PowerScale { Full, Ends, None };
struct SpectrumAxesParts
{
    bool frequency = true;
    bool time = true;
    PowerScale power = PowerScale::Full;
    // The channel's name beside its surface, rather than once in the corner.
    bool labelBesideSurface = false;
    // Stacked layers carry their name at the layer's corner; side-by-side surfaces under their front edge.
    bool labelAtLayerCorner = false;
};

// eyeOnLeft: the camera is on the low-frequency side, so the time axis goes on the left.
SpectrumAxesParts axesPartsFor(SpectrumLayout layout, int surface, int count, bool eyeOnLeft);

// The camera that opens a stack: low enough to look across the layers, framing all of them.
SpectrumCamera stackedCamera(int count, float heightScale, float aspect);
