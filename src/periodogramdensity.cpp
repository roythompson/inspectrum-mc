/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "periodogramdensity.h"
#include "spectrogramcolormap.h"

#include <algorithm>
#include <cmath>

void PeriodogramDensity::reset(int columns, float powerMinDb, float powerMaxDb)
{
    width = std::max(0, columns);
    lowDb = powerMinDb;
    highDb = std::max(powerMaxDb, powerMinDb + 1.0f);
    cells.assign(static_cast<std::size_t>(width) * rows(), 0.0f);
    weight = 0.0;
}

void PeriodogramDensity::clear()
{
    std::fill(cells.begin(), cells.end(), 0.0f);
    weight = 0.0;
}

void PeriodogramDensity::add(const float *power)
{
    const float rowsPerDb = rows() / (highDb - lowDb);
    for (int column = 0; column < width; ++column) {
        // Clamped as a float: casting infinity to int is undefined. NaN fails the test, so lands in row 0.
        const float position = std::min((power[column] - lowDb) * rowsPerDb, rows() - 1.0f);
        const int row = position >= 1.0f ? static_cast<int>(position) : 0;
        cells[static_cast<std::size_t>(row) * width + column] += 1.0f;
    }
    weight += 1.0;
}

void PeriodogramDensity::merge(const PeriodogramDensity &other)
{
    if (other.cells.size() != cells.size())
        return;
    for (std::size_t index = 0; index < cells.size(); ++index)
        cells[index] += other.cells[index];
    weight += other.weight;
}

void PeriodogramDensity::fade(double seconds, double halfLifeSeconds)
{
    if (!(seconds > 0.0))
        return;
    const float factor = halfLifeSeconds > 0.0
        ? static_cast<float>(std::exp2(-seconds / halfLifeSeconds)) : 0.0f;
    for (float &cell : cells)
        cell *= factor;
    weight *= factor;
}

float PeriodogramDensity::hits(int column, int row) const
{
    if (column < 0 || column >= width || row < 0 || row >= rows())
        return 0.0f;
    return cells[static_cast<std::size_t>(row) * width + column];
}

QImage PeriodogramDensity::image(const QColor &tint, double referenceHits) const
{
    QImage image(width, rows(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    if (width == 0 || weight <= 0.0)
        return image;

    // The map runs from bright (0) to dark (255). A whole hit starts a quarter of the way up, so a
    // rare one is seen; a cell's share of the reference, on a log scale, lifts it from there.
    const auto colormap = spectrogramColormap(tint);
    const double floorLevel = 64.0;
    const double logTotal = std::log1p(std::max(weight, referenceHits));
    for (int row = 0; row < rows(); ++row) {
        QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(rows() - 1 - row));
        const float *cellRow = cells.data() + static_cast<std::size_t>(row) * width;
        for (int column = 0; column < width; ++column) {
            const double hits = cellRow[column];
            const int level = std::min(255, static_cast<int>(std::lround(
                floorLevel * std::min(hits, 1.0)
                + (255.0 - floorLevel) * std::log1p(hits) / logTotal)));
            if (level > 0)
                line[column] = colormap[255 - level] | 0xff000000u;
        }
    }
    return image;
}

PeriodogramDensityStarts periodogramDensityStarts(std::size_t fromSample, std::size_t toSample,
                                                  int fftSize, std::size_t budget,
                                                  std::size_t sampleCount, std::size_t wraps)
{
    PeriodogramDensityStarts frame;
    if (fftSize < 1 || budget == 0)
        return frame;
    const std::size_t size = static_cast<std::size_t>(fftSize);
    // Count complete FFTs, not samples, across the tail, whole loops and head.
    // This restarts alignment at zero and shares one sampling budget across wraps.
    const std::size_t perLoop = sampleCount / size;
    if (!perLoop)
        return frame;
    const auto nextFFT = [=](std::size_t sample) {
        return std::min(perLoop, sample / size + (sample % size != 0));
    };
    const std::size_t first = nextFFT(fromSample);
    const std::size_t end = wraps * perLoop + nextFFT(toSample);
    frame.passed = end > first ? end - first : 0;
    const std::size_t counted = std::min(frame.passed, budget);
    frame.sampling = (frame.passed + budget - 1) / budget;
    frame.sampling = std::max<std::size_t>(1, frame.sampling);
    frame.starts.reserve(counted);
    for (std::size_t index = 0; index < counted; ++index)
        frame.starts.push_back(((first + index * frame.passed / counted) % perLoop) * size);
    return frame;
}
