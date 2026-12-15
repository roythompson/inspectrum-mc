/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumwaterfall.h"

#include <algorithm>
#include <cstddef>
#include <limits>

WaterfallLayout waterfallLayout(size_t windowSamples, int fftSize, int maxRows)
{
    WaterfallLayout layout;
    if (fftSize < 2 || windowSamples == 0 || maxRows < 1)
        return layout;
    // The same row count gridShape() gives the window.
    const size_t lineSpacing = static_cast<size_t>(fftSize / 2);
    layout.rows = static_cast<int>(
        std::max<size_t>(1, std::min<size_t>(static_cast<size_t>(maxRows), windowSamples / lineSpacing)));
    layout.samplesPerRow = windowSamples / static_cast<size_t>(layout.rows);
    return layout;
}

size_t waterfallPlayedEnd(const WaterfallLayout &layout, size_t playhead)
{
    return layout.samplesPerRow > 0 ? playhead / layout.samplesPerRow : 0;
}

WaterfallStep waterfallStep(const WaterfallLayout &layout, const WaterfallRows *shown,
                            size_t playedEnd)
{
    WaterfallStep step;
    const size_t rows = static_cast<size_t>(std::max(layout.rows, 0));
    step.next.first = playedEnd > rows ? playedEnd - rows : 0;
    step.next.builtEnd = playedEnd;
    // Only a step forward that still overlaps the rows shown can keep them.
    step.keepShown = shown && playedEnd >= shown->builtEnd && shown->builtEnd > step.next.first;
    step.buildFirst = step.keepShown ? shown->builtEnd : step.next.first;
    step.buildEnd = playedEnd;
    return step;
}

SpectrumGridRequest waterfallRequest(const WaterfallLayout &layout, size_t firstRow, size_t endRow,
                                     const SpectrumGridRequest &base)
{
    SpectrumGridRequest request;
    request.fftSize = base.fftSize;
    request.realSignal = base.realSignal;
    request.maxColumns = base.maxColumns;
    request.firstSample = firstRow * layout.samplesPerRow;
    request.lastSample = endRow * layout.samplesPerRow;
    request.maxRows = static_cast<int>(endRow - firstRow);
    request.lineBudget = waterfallLinesPerRow * request.maxRows;
    return request;
}

void applyWaterfallStep(const WaterfallLayout &layout, const WaterfallRows &shown,
                        const WaterfallStep &step, int columns, const float *built,
                        std::vector<float> &cells)
{
    const size_t width = static_cast<size_t>(columns);
    const size_t rows = static_cast<size_t>(layout.rows);
    const float empty = -std::numeric_limits<float>::infinity();
    cells.resize(rows * width, empty);
    const size_t first = step.next.first;
    size_t kept = 0;
    if (step.keepShown) {
        const size_t shift = first - shown.first;
        kept = shown.builtEnd - first;
        std::copy(cells.begin() + static_cast<std::ptrdiff_t>(shift * width),
                  cells.begin() + static_cast<std::ptrdiff_t>((shift + kept) * width), cells.begin());
    }
    std::fill(cells.begin() + static_cast<std::ptrdiff_t>(kept * width), cells.end(), empty);
    if (built && step.buildEnd > step.buildFirst)
        std::copy(built, built + (step.buildEnd - step.buildFirst) * width,
                  cells.begin() + static_cast<std::ptrdiff_t>((step.buildFirst - first) * width));
}
