/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// The speed slider runs on a log scale from slowestPlaybackSpeed to fastestPlaybackSpeed; 1 is real time.
constexpr double slowestPlaybackSpeed = 0.001;
constexpr double fastestPlaybackSpeed = 4.0;
constexpr int playbackSpeedSteps = 1000;

// Rounded to two significant figures, so the label reads 0.37× and the old speeds land exactly.
inline double playbackSpeedAt(int position)
{
    const double fraction = std::min(std::max(position, 0), playbackSpeedSteps) / double(playbackSpeedSteps);
    const double raw = slowestPlaybackSpeed * std::pow(fastestPlaybackSpeed / slowestPlaybackSpeed, fraction);
    const double scale = std::pow(10.0, 1.0 - std::floor(std::log10(raw) + 1e-9));
    return std::round(raw * scale) / scale;
}

inline int playbackSpeedPosition(double speed)
{
    const double clamped = std::min(std::max(speed, slowestPlaybackSpeed), fastestPlaybackSpeed);
    return static_cast<int>(std::lround(playbackSpeedSteps * std::log(clamped / slowestPlaybackSpeed)
                                        / std::log(fastestPlaybackSpeed / slowestPlaybackSpeed)));
}

// The playhead's sample position; at speed 1 it moves one second of samples
// per second of wall time.
class PlaybackClock
{
public:
    void setLength(std::uint64_t samples)
    {
        length = samples;
        seek(position());
    }
    void setSampleRate(double rate) { sampleRate = rate; }
    void setSpeed(double value) { speed = value; }
    double currentSpeed() const { return speed; }
    void setLooping(bool value) { looping = value; }
    void seek(std::uint64_t sample)
    {
        exactPosition = static_cast<double>(std::min(sample, lastSample()));
    }
    // Summing many short ticks lands a hair below a whole sample.
    std::uint64_t position() const
    {
        return static_cast<std::uint64_t>(std::floor(exactPosition + 1.0e-6));
    }
    bool isPlaying() const { return playing; }
    void setPlaying(bool value)
    {
        if (value && !playing && length > 0 && position() >= lastSample())
            exactPosition = 0.0;
        playing = value && length > 0;
    }
    // Return the number of recording boundaries crossed while looping.
    std::uint64_t advance(double wallSeconds)
    {
        if (!playing || !(sampleRate > 0.0))
            return 0;
        exactPosition += wallSeconds * sampleRate * speed;
        const double end = static_cast<double>(length);
        if (exactPosition < end)
            return 0;
        if (looping) {
            const auto wraps = static_cast<std::uint64_t>(exactPosition / end);
            exactPosition = std::fmod(exactPosition, end);
            return wraps;
        }
        exactPosition = static_cast<double>(lastSample());
        playing = false;
        return 0;
    }

private:
    std::uint64_t lastSample() const { return length > 0 ? length - 1 : 0; }

    std::uint64_t length = 0;
    double exactPosition = 0.0;
    double sampleRate = 0.0;
    double speed = 1.0;
    bool looping = false;
    bool playing = false;
};
