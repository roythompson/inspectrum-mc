/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <cstddef>
#include <vector>

class CollectionChannelLayout
{
public:
    enum class Mode {
        Stacked,
        Overlay,
    };

    void reset(std::size_t channelCount)
    {
        visibility.assign(channelCount, true);
        layoutMode = Mode::Stacked;
    }

    bool setVisible(std::size_t channel, bool visible)
    {
        if (channel >= visibility.size())
            return false;
        visibility[channel] = visible;
        return true;
    }

    bool isVisible(std::size_t channel) const
    {
        return channel < visibility.size() && visibility[channel];
    }

    std::size_t channelCount() const { return visibility.size(); }

    std::size_t visibleCount() const
    {
        std::size_t count = 0;
        for (bool visible : visibility)
            count += visible ? 1 : 0;
        return count;
    }

    void setMode(Mode mode) { layoutMode = mode; }
    Mode mode() const { return layoutMode; }

    int rowFor(std::size_t channel) const
    {
        if (!isVisible(channel))
            return -1;
        if (layoutMode == Mode::Overlay)
            return 0;

        int row = 0;
        for (std::size_t index = 0; index < channel; ++index)
            row += visibility[index] ? 1 : 0;
        return row;
    }

    std::size_t rowCount() const
    {
        const auto count = visibleCount();
        return layoutMode == Mode::Overlay && count > 0 ? 1 : count;
    }

private:
    std::vector<bool> visibility;
    Mode layoutMode = Mode::Stacked;
};
