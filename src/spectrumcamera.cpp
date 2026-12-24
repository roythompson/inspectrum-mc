/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumcamera.h"

#include <QtMath>
#include <algorithm>
#include <cmath>

namespace {

constexpr float verticalFieldOfViewDegrees = 40.0f;
constexpr float degreesPerPixel = 0.4f;
constexpr float minimumPitchDegrees = 5.0f;
constexpr float maximumPitchDegrees = 89.0f;
const QVector3D worldUp{0.0f, 1.0f, 0.0f};

}

// Out-of-line definitions for C++14, where qBound binds these by reference.
constexpr float SpectrumCamera::minimumDistance;
constexpr float SpectrumCamera::maximumDistance;

QVector3D SpectrumCamera::eye() const
{
    const float yaw = qDegreesToRadians(yawDegrees);
    const float pitch = qDegreesToRadians(pitchDegrees);
    return target + distance * QVector3D(std::cos(pitch) * std::sin(yaw), std::sin(pitch),
                                         std::cos(pitch) * std::cos(yaw));
}

QMatrix4x4 SpectrumCamera::viewProjection(float aspect) const
{
    QMatrix4x4 projection;
    projection.perspective(verticalFieldOfViewDegrees, aspect, 0.01f, 50.0f);
    QMatrix4x4 view;
    view.lookAt(eye(), target, worldUp);
    return projection * view;
}

void SpectrumCamera::orbit(float dxPixels, float dyPixels)
{
    yawDegrees -= dxPixels * degreesPerPixel;
    pitchDegrees = qBound(minimumPitchDegrees, pitchDegrees + dyPixels * degreesPerPixel,
                          maximumPitchDegrees);
}

void SpectrumCamera::zoom(float wheelSteps)
{
    distance = qBound(minimumDistance, distance * std::pow(0.85f, wheelSteps), farthestDistance);
}

void SpectrumCamera::pan(float dxPixels, float dyPixels, int viewportHeight)
{
    if (viewportHeight <= 0)
        return;
    // World units per pixel at the target's depth, so the surface follows the pointer.
    const float unitsPerPixel = 2.0f * distance
        * std::tan(qDegreesToRadians(verticalFieldOfViewDegrees) / 2.0f) / viewportHeight;
    const QVector3D forward = (target - eye()).normalized();
    const QVector3D right = QVector3D::crossProduct(forward, worldUp).normalized();
    const QVector3D up = QVector3D::crossProduct(right, forward);
    target += (-right * dxPixels + up * dyPixels) * unitsPerPixel;
}

void SpectrumCamera::reset()
{
    *this = SpectrumCamera();
}
