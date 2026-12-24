/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QMatrix4x4>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QVector3D>
#include <vector>

#include "spectrumgrid.h"

struct AxisTick
{
    double fraction;  // 0 at the start of the axis, 1 at its end
    QString text;
};

std::vector<AxisTick> frequencyTicks(double lowHz, double highHz, bool signedOffset, int targetCount);
std::vector<AxisTick> timeTicks(double firstSeconds, double lastSeconds, int targetCount);
// Fractions are heights between Power min (0) and Power max (1).
std::vector<AxisTick> powerTicks(int powerMin, int powerMax, int targetCount);

// Where a grid sits in time and frequency. Each cell is reported at its centre.
struct SpectrumGridAxes
{
    double firstSeconds = 0.0;
    double lastSeconds = 0.0;
    double lowHz = 0.0;
    double highHz = 0.0;
    int rows = 0;
    int columns = 0;

    double timeAtRow(int row) const;
    double frequencyAtColumn(int column) const;
};

// centreHz is added to the grid's offsets: 0 for relative frequencies.
SpectrumGridAxes spectrumGridAxes(const SpectrumGrid &grid, double sampleRate, double centreHz);

// The surface the renderer draws: x is frequency and z time over [0, 1], one
// vertex at each cell centre, height in [0, heightScale].
struct SpectrumHeightField
{
    int rows;
    int columns;
    const float *dB;
    int powerMin;
    int powerMax;
    float heightScale;

    float heightAt(float x, float z) const;
};

// The cell where a ray first meets the surface, or false if it misses.
bool pickSurfaceCell(const SpectrumHeightField &field, QVector3D origin, QVector3D direction,
                     int &row, int &column);

// A surface placed in the scene by its model matrix.
struct PlacedHeightField
{
    SpectrumHeightField field;
    QMatrix4x4 model;
};

// The nearest of several placed surfaces that the ray meets, and the cell on it.
bool pickAcrossSurfaces(const std::vector<PlacedHeightField> &surfaces, QVector3D origin,
                        QVector3D direction, int &surface, int &row, int &column);

// The ray from the camera through a pixel of a view of the given size.
void rayThroughPixel(const QMatrix4x4 &viewProjection, QSizeF size, QPointF pixel,
                     QVector3D &origin, QVector3D &direction);

// "frequency   time   power" for a hovered cell.
QString spectrumHoverText(const SpectrumGridAxes &axes, int row, int column, float dB,
                          bool signedFrequency);
