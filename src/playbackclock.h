/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// The speeds playback offers, fastest first; 1 is real time.
constexpr double playbackSpeeds[] = {4.0, 2.0, 1.0, 0.5, 0.1, 0.01, 0.001};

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
    void advance(double wallSeconds)
    {
        if (!playing || !(sampleRate > 0.0))
            return;
        exactPosition += wallSeconds * sampleRate * speed;
        const double end = static_cast<double>(length);
        if (exactPosition < end)
            return;
        if (looping) {
            exactPosition = std::fmod(exactPosition, end);
        } else {
            exactPosition = static_cast<double>(lastSample());
            playing = false;
        }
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
