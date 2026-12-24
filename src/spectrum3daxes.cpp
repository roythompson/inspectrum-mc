/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrum3daxes.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "axisformat.h"

namespace {

// Round values from low to high, a niceStep apart.
std::vector<double> tickValues(double low, double high, int targetCount, double &step)
{
    std::vector<double> values;
    if (!(high > low))
        return values;
    step = niceStep(high - low, targetCount);
    // The small slack keeps a value such as 1.540 from rounding past itself.
    for (double index = std::ceil(low / step - 1e-9); index * step <= high + step * 1e-9; ++index)
        values.push_back(index * step);
    return values;
}

}

std::vector<AxisTick> frequencyTicks(double lowHz, double highHz, bool signedOffset, int targetCount)
{
    double step = 0.0;
    const double largest = std::max(std::abs(lowHz), std::abs(highHz));
    std::vector<AxisTick> ticks;
    for (double hz : tickValues(lowHz, highHz, targetCount, step)) {
        ticks.push_back({(hz - lowHz) / (highHz - lowHz),
                         frequencyText(hz, largest, step, signedOffset)});
    }
    return ticks;
}

std::vector<AxisTick> timeTicks(double firstSeconds, double lastSeconds, int targetCount)
{
    double step = 0.0;
    std::vector<AxisTick> ticks;
    for (double seconds : tickValues(firstSeconds, lastSeconds, targetCount, step)) {
        const int decimals = std::max(0, static_cast<int>(std::ceil(-std::log10(step) - 1e-9)));
        ticks.push_back({(seconds - firstSeconds) / (lastSeconds - firstSeconds),
                         QString::number(seconds, 'f', decimals) + QStringLiteral(" s")});
    }
    return ticks;
}

std::vector<AxisTick> powerTicks(int powerMin, int powerMax, int targetCount)
{
    double step = 0.0;
    std::vector<AxisTick> ticks;
    for (double dB : tickValues(powerMin, powerMax, targetCount, step)) {
        ticks.push_back({(dB - powerMin) / (powerMax - powerMin),
                         QString::number(dB, 'f', 0) + QStringLiteral(" dB")});
    }
    return ticks;
}

double SpectrumGridAxes::timeAtRow(int row) const
{
    return firstSeconds + (row + 0.5) * (lastSeconds - firstSeconds) / std::max(1, rows);
}

double SpectrumGridAxes::frequencyAtColumn(int column) const
{
    return lowHz + (column + 0.5) * (highHz - lowHz) / std::max(1, columns);
}

SpectrumGridAxes spectrumGridAxes(const SpectrumGrid &grid, double sampleRate, double centreHz)
{
    SpectrumGridAxes axes;
    if (!(sampleRate > 0.0))
        return axes;
    axes.firstSeconds = grid.firstSample / sampleRate;
    axes.lastSeconds = (grid.firstSample + grid.rows * grid.samplesPerRow) / sampleRate;
    axes.lowHz = centreHz + grid.lowestOffsetHz;
    axes.highHz = centreHz + grid.highestOffsetHz;
    axes.rows = grid.rows;
    axes.columns = grid.columns;
    return axes;
}

float SpectrumHeightField::heightAt(float x, float z) const
{
    // Bilinear between the cell-centre vertices, as the mesh interpolates.
    const float u = qBound(0.0f, x * columns - 0.5f, float(columns - 1));
    const float v = qBound(0.0f, z * rows - 0.5f, float(rows - 1));
    const int column = std::min(static_cast<int>(u), columns - 2);
    const int row = std::min(static_cast<int>(v), rows - 2);
    const float fu = u - column;
    const float fv = v - row;
    const float range = static_cast<float>(std::max(1, std::abs(powerMax - powerMin)));
    auto height = [&](int r, int c) {
        const float value = dB[r * columns + c];
        if (!std::isfinite(value))
            return 0.0f;
        return (1.0f - qBound(0.0f, (powerMax - value) / range, 1.0f)) * heightScale;
    };
    const float top = height(row, column) * (1 - fu) + height(row, column + 1) * fu;
    const float bottom = height(row + 1, column) * (1 - fu) + height(row + 1, column + 1) * fu;
    return top * (1 - fv) + bottom * fv;
}

bool pickSurfaceCell(const SpectrumHeightField &field, QVector3D origin, QVector3D direction,
                     int &row, int &column)
{
    if (field.rows < 2 || field.columns < 2 || direction.isNull())
        return false;

    // Clip the ray to the box the surface stands in.
    float enter = 0.0f;
    float leave = 1e9f;
    const float low[3] = {0.0f, 0.0f, 0.0f};
    const float high[3] = {1.0f, field.heightScale + 1e-4f, 1.0f};
    for (int axis = 0; axis < 3; ++axis) {
        const float o = origin[axis];
        const float d = direction[axis];
        if (std::abs(d) < 1e-9f) {
            if (o < low[axis] || o > high[axis])
                return false;
            continue;
        }
        float near = (low[axis] - o) / d;
        float far = (high[axis] - o) / d;
        if (near > far)
            std::swap(near, far);
        enter = std::max(enter, near);
        leave = std::min(leave, far);
    }
    if (enter > leave)
        return false;

    // Step a quarter cell at a time across the ground, so no fin is skipped.
    const float across = std::hypot(direction.x(), direction.z());
    const float cell = 1.0f / std::max(field.rows, field.columns);
    const float step = across > 1e-6f ? 0.25f * cell / across : (leave - enter) / 4.0f;
    auto below = [&](float t) {
        const QVector3D point = origin + direction * t;
        return point.y() <= field.heightAt(point.x(), point.z());
    };
    float previous = enter;
    for (float t = enter; t <= leave + step; t += step) {
        const float clamped = std::min(t, leave);
        if (below(clamped)) {
            float outside = previous;
            float inside = clamped;
            for (int iteration = 0; iteration < 12; ++iteration) {
                const float middle = (outside + inside) / 2.0f;
                (below(middle) ? inside : outside) = middle;
            }
            const QVector3D hit = origin + direction * inside;
            column = qBound(0, static_cast<int>(hit.x() * field.columns), field.columns - 1);
            row = qBound(0, static_cast<int>(hit.z() * field.rows), field.rows - 1);
            return true;
        }
        previous = clamped;
    }
    return false;
}

void rayThroughPixel(const QMatrix4x4 &viewProjection, QSizeF size, QPointF pixel,
                     QVector3D &origin, QVector3D &direction)
{
    const float x = 2.0f * pixel.x() / size.width() - 1.0f;
    const float y = 1.0f - 2.0f * pixel.y() / size.height();
    const QMatrix4x4 inverse = viewProjection.inverted();
    const QVector4D nearPoint = inverse * QVector4D(x, y, -1.0f, 1.0f);
    const QVector4D farPoint = inverse * QVector4D(x, y, 1.0f, 1.0f);
    origin = nearPoint.toVector3D() / nearPoint.w();
    direction = farPoint.toVector3D() / farPoint.w() - origin;
}

QString spectrumHoverText(const SpectrumGridAxes &axes, int row, int column, float dB,
                          bool signedFrequency)
{
    const double hz = axes.frequencyAtColumn(column);
    QString frequency = QString::number(hz / 1e6, 'f', 6);
    if (signedFrequency && hz > 0.0)
        frequency.prepend(QLatin1Char('+'));
    const QString power = std::isfinite(dB) ? QString::number(dB, 'f', 1) : QStringLiteral("—");
    return QStringLiteral("%1 MHz   %2 s   %3 dB")
        .arg(frequency, QString::number(axes.timeAtRow(row), 'f', 6), power);
}

bool pickAcrossSurfaces(const std::vector<PlacedHeightField> &surfaces, QVector3D origin,
                        QVector3D direction, int &surface, int &row, int &column)
{
    float nearest = std::numeric_limits<float>::max();
    for (size_t index = 0; index < surfaces.size(); ++index) {
        const PlacedHeightField &placed = surfaces[index];
        bool invertible = false;
        const QMatrix4x4 toSurface = placed.model.inverted(&invertible);
        int hitRow = 0;
        int hitColumn = 0;
        if (!invertible
            || !pickSurfaceCell(placed.field, toSurface.map(origin), toSurface.mapVector(direction), hitRow,
                                hitColumn))
            continue;
        const float x = (hitColumn + 0.5f) / placed.field.columns;
        const float z = (hitRow + 0.5f) / placed.field.rows;
        const float distance = (placed.model.map(QVector3D(x, placed.field.heightAt(x, z), z)) - origin).length();
        if (distance < nearest) {
            nearest = distance;
            surface = static_cast<int>(index);
            row = hitRow;
            column = hitColumn;
        }
    }
    return nearest < std::numeric_limits<float>::max();
}
