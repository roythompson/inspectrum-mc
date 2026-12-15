/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <cstddef>
#include <vector>

#include "spectrumgrid.h"

// The most FFT lines a waterfall row holds while playing: the panel preview's 8192 lines over 512 rows.
constexpr int waterfallLinesPerRow = 16;

// Row k covers samples [k * samplesPerRow, (k + 1) * samplesPerRow). A whole number of samples per
// row lets a row built on its own equal the same row in a build of the whole window, to the bit.
struct WaterfallLayout
{
    int rows = 0;
    size_t samplesPerRow = 0;
};

// As many rows as the grid builder gives a window of this length.
WaterfallLayout waterfallLayout(size_t windowSamples, int fftSize, int maxRows);

// The row after the last one that has fully played.
size_t waterfallPlayedEnd(const WaterfallLayout &layout, size_t playhead);

// Rows [first, first + layout.rows) are on screen; [first, builtEnd) hold cells and the rest have
// not played yet.
struct WaterfallRows
{
    size_t first = 0;
    size_t builtEnd = 0;
};

struct WaterfallStep
{
    WaterfallRows next;
    // Rows to build, [buildFirst, buildEnd); empty when nothing new has played.
    size_t buildFirst = 0;
    size_t buildEnd = 0;
    // The rows already on screen that overlap the new window move back; otherwise all are dropped.
    bool keepShown = false;
};

WaterfallStep waterfallStep(const WaterfallLayout &layout, const WaterfallRows *shown,
                            size_t playedEnd);

// A request for rows [firstRow, endRow), with fftSize, realSignal and maxColumns from base.
SpectrumGridRequest waterfallRequest(const WaterfallLayout &layout, size_t firstRow, size_t endRow,
                                     const SpectrumGridRequest &base);

// Turns the cells of shown (layout.rows x columns) into those of step.next: kept rows move back,
// the built rows land, and rows not yet played read -infinity.
void applyWaterfallStep(const WaterfallLayout &layout, const WaterfallRows &shown,
                        const WaterfallStep &step, int columns, const float *built,
                        std::vector<float> &cells);
