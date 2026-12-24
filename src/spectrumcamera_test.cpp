/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumcamera.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void test_default_view_looks_down_from_the_low_frequency_latest_corner()
{
    const SpectrumCamera camera;

    const QVector3D eye = camera.eye();

    require(eye.y() > camera.target.y(), "the default camera was not above the surface");
    require(eye.x() < camera.target.x() && eye.z() > camera.target.z(),
            "the default camera did not look from the low-frequency, latest corner");
}

void test_target_projects_to_the_centre_of_the_view()
{
    const SpectrumCamera camera;

    const QVector4D clip = camera.viewProjection(1.5f) * QVector4D(camera.target, 1.0f);

    require(std::abs(clip.x() / clip.w()) < 1e-4f && std::abs(clip.y() / clip.w()) < 1e-4f,
            "the target was not at the centre of the view");
}

void test_higher_frequency_is_to_the_right()
{
    const SpectrumCamera camera;

    const QVector4D clip = camera.viewProjection(1.5f)
        * QVector4D(camera.target + QVector3D(0.1f, 0.0f, 0.0f), 1.0f);

    require(clip.x() / clip.w() > 0.0f, "higher frequency was drawn to the left");
}

void test_dragging_right_turns_the_camera_around_the_target()
{
    SpectrumCamera camera;
    const float distanceBefore = (camera.eye() - camera.target).length();
    const float yawBefore = camera.yawDegrees;

    camera.orbit(100.0f, 0.0f);

    require(std::abs(camera.yawDegrees - (yawBefore - 40.0f)) < 1e-4f,
            "a 100 pixel drag did not turn the camera 40 degrees");
    require(std::abs((camera.eye() - camera.target).length() - distanceBefore) < 1e-4f,
            "orbiting changed the distance to the target");
}

void test_pitch_stays_between_grazing_and_straight_down()
{
    SpectrumCamera camera;

    camera.orbit(0.0f, 10000.0f);
    const float highest = camera.pitchDegrees;
    camera.orbit(0.0f, -10000.0f);
    const float lowest = camera.pitchDegrees;

    require(std::abs(highest - 89.0f) < 1e-4f, "pitch did not stop just short of straight down");
    require(std::abs(lowest - 5.0f) < 1e-4f, "pitch did not stop above the surface");
}

void test_wheel_zooms_within_limits()
{
    SpectrumCamera camera;
    const float before = camera.distance;

    camera.zoom(1.0f);
    const float closer = camera.distance;
    camera.zoom(1000.0f);
    const float nearest = camera.distance;
    camera.zoom(-1000.0f);
    const float farthest = camera.distance;

    require(closer < before, "zooming in did not move the camera closer");
    require(std::abs(nearest - SpectrumCamera::minimumDistance) < 1e-4f, "zoom passed the near limit");
    require(std::abs(farthest - SpectrumCamera::maximumDistance) < 1e-4f, "zoom passed the far limit");
}

void test_panning_moves_the_target_across_the_view()
{
    SpectrumCamera camera;
    camera.yawDegrees = 0.0f;
    camera.pitchDegrees = 89.0f;
    const QVector3D before = camera.target;

    camera.pan(100.0f, 0.0f, 500);

    // From above, looking towards earlier time with +x to the right, a rightward drag
    // pulls the surface right, so the target moves to lower x.
    require(camera.target.x() < before.x(), "dragging right did not pull the surface right");
    require(std::abs(camera.target.y() - before.y()) < 1e-3f, "panning from above changed the height");
}

void test_reset_restores_the_default_view()
{
    SpectrumCamera camera;
    camera.orbit(300.0f, 200.0f);
    camera.zoom(3.0f);
    camera.pan(50.0f, 50.0f, 500);

    camera.reset();

    const SpectrumCamera fresh;
    require(camera.yawDegrees == fresh.yawDegrees && camera.pitchDegrees == fresh.pitchDegrees
            && camera.distance == fresh.distance && camera.target == fresh.target,
            "reset did not restore the default view");
}

}

int main()
{
    try {
        test_default_view_looks_down_from_the_low_frequency_latest_corner();
        test_target_projects_to_the_centre_of_the_view();
        test_higher_frequency_is_to_the_right();
        test_dragging_right_turns_the_camera_around_the_target();
        test_pitch_stays_between_grazing_and_straight_down();
        test_wheel_zooms_within_limits();
        test_panning_moves_the_target_across_the_view();
        test_reset_restores_the_default_view();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
