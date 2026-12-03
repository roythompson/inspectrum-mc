/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <cstddef>

enum class CollectionOverlayColorMode
{
    DominantChannel = 0,
    RgbMix = 1,
    BlendedHues = 2,
};

inline const char *collectionChannelColorName(std::size_t channel)
{
    static const char *colors[] = {
        "#ff5252", // red
        "#40c4ff", // cyan
        "#ffd740", // amber
        "#69f0ae", // green
        "#e040fb", // magenta
        "#ff6e40", // orange
        "#b388ff", // violet
        "#18ffff", // aqua
    };
    return colors[channel % (sizeof(colors) / sizeof(colors[0]))];
}

inline const char *collectionRgbChannelColorName(std::size_t channel)
{
    static const char *colors[] = {
        "#ff0000", // red
        "#00ff00", // green
        "#0000ff", // blue
        "#ffff00", // yellow
        "#ff00ff", // magenta
        "#00ffff", // cyan
    };
    return colors[channel % (sizeof(colors) / sizeof(colors[0]))];
}
