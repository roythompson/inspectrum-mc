/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QMatrix4x4>
#include <QVector3D>

// Orbits a target over the unit surface: x is frequency, z is time, y is height.
struct SpectrumCamera
{
    static constexpr float minimumDistance = 0.4f;
    static constexpr float maximumDistance = 6.0f;

    float yawDegrees = -35.0f;
    float pitchDegrees = 35.0f;
    float distance = 1.9f;
    QVector3D target{0.5f, 0.1f, 0.5f};
    // How far the wheel may pull back; a tall stack needs more than the default.
    float farthestDistance = maximumDistance;

    QVector3D eye() const;
    QMatrix4x4 viewProjection(float aspect) const;

    void orbit(float dxPixels, float dyPixels);
    void zoom(float wheelSteps);
    void pan(float dxPixels, float dyPixels, int viewportHeight);
    void reset();
};
