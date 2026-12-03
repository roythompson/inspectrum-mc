/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <numeric>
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
        order.resize(channelCount);
        std::iota(order.begin(), order.end(), std::size_t{0});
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

    // Channel indices from the top of the stacked layout to the bottom.
    const std::vector<std::size_t> &displayOrder() const { return order; }

    bool setDisplayOrder(const std::vector<std::size_t> &newOrder)
    {
        if (newOrder.size() != order.size())
            return false;
        auto sorted = newOrder;
        std::sort(sorted.begin(), sorted.end());
        for (std::size_t index = 0; index < sorted.size(); ++index) {
            if (sorted[index] != index)
                return false;
        }
        order = newOrder;
        return true;
    }

    // before == channelCount() moves the channel to the bottom.
    bool moveChannelBefore(std::size_t channel, std::size_t before)
    {
        if (channel >= order.size() || before > order.size())
            return false;
        if (channel == before)
            return true;
        order.erase(std::find(order.begin(), order.end(), channel));
        const auto target = before == channelCount()
            ? order.end() : std::find(order.begin(), order.end(), before);
        order.insert(target, channel);
        return true;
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
        for (std::size_t index : order) {
            if (index == channel)
                break;
            row += visibility[index] ? 1 : 0;
        }
        return row;
    }

    std::size_t rowCount() const
    {
        const auto count = visibleCount();
        return layoutMode == Mode::Overlay && count > 0 ? 1 : count;
    }

private:
    std::vector<bool> visibility;
    std::vector<std::size_t> order;
    Mode layoutMode = Mode::Stacked;
};
