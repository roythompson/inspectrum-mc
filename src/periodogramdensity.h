/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QColor>
#include <QImage>

#include <cstddef>
#include <limits>
#include <vector>

// How often each power has been seen in each frequency bin, fading with time, as fosphor draws.
class PeriodogramDensity
{
public:
    static int rows() { return 256; }

    // Empties the grid and gives it a new shape; row 0 is powerMin, the top row powerMax.
    void reset(int columns, float powerMinDb, float powerMaxDb);
    void clear();
    int columns() const { return width; }
    float powerMinDb() const { return lowDb; }
    float powerMaxDb() const { return highDb; }
    bool empty() const { return weight == 0.0; }

    // One FFT: columns() powers in dB, one hit per column.
    void add(const float *power);
    // Adds another grid of the same shape, as if its FFTs had been added here.
    void merge(const PeriodogramDensity &other);
    // Hits halve every halfLifeSeconds.
    void fade(double seconds, double halfLifeSeconds);

    float hits(int column, int row) const;
    // The hits every column has had, after fading.
    double total() const { return weight; }

    // columns() × rows() pixels, powerMax at the top: a cell's colour comes from
    // spectrogramColormap(tint), brighter with the log of its hits; cells with none are transparent.
    // A whole hit is a quarter bright; above that, brightness is relative to reference hits, or to
    // total() if that is more, so cells fade while the reference holds.
    QImage image(const QColor &tint, double referenceHits = 0.0) const;

private:
    int width = 0;
    float lowDb = 0.0f;
    float highDb = 1.0f;
    double weight = 0.0;
    std::vector<float> cells;
};

// The FFTs one redraw adds while playing: every start that is a multiple of fftSize in
// [fromSample, toSample), or an even spread of budget of them when there are more.
struct PeriodogramDensityStarts
{
    std::vector<std::size_t> starts;
    std::size_t passed = 0;
    // 1 in sampling FFTs is counted; 1 when every FFT is.
    std::size_t sampling = 1;
};

PeriodogramDensityStarts periodogramDensityStarts(std::size_t fromSample, std::size_t toSample,
                                                  int fftSize, std::size_t budget,
                                                  std::size_t sampleCount = std::numeric_limits<std::size_t>::max(),
                                                  std::size_t wraps = 0);
