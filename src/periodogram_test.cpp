/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "periodogram.h"
#include "playbackclock.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

// Samples before switchSample hold a tone at firstHz; the rest one at secondHz.
// An amplitude of zero gives silence.
class ToneSource : public SampleSource<std::complex<float>>
{
public:
    ToneSource(size_t length, double sampleRate, double firstHz, float firstAmplitude,
               double secondHz, float secondAmplitude, size_t switchSample)
        : sampleRate(sampleRate)
    {
        for (size_t index = 0; index < length; ++index) {
            const bool first = index < switchSample;
            const double hz = first ? firstHz : secondHz;
            const float amplitude = first ? firstAmplitude : secondAmplitude;
            const double phase = 2.0 * M_PI * hz * index / sampleRate;
            samples.emplace_back(amplitude * std::cos(phase), amplitude * std::sin(phase));
        }
    }

    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t length) override
    {
        if (start + length > samples.size())
            return nullptr;
        std::unique_ptr<std::complex<float>[]> buffer(new std::complex<float>[length]);
        std::copy(samples.begin() + start, samples.begin() + start + length, buffer.get());
        return buffer;
    }
    size_t count() override { return samples.size(); }
    double rate() override { return sampleRate; }
    float relativeBandwidth() override { return 1.0f; }

private:
    std::vector<std::complex<float>> samples;
    double sampleRate;
};

int peakBin(const std::vector<float> &power)
{
    return static_cast<int>(std::max_element(power.begin(), power.end()) - power.begin());
}

void test_tone_peaks_at_its_bin_with_dc_in_the_middle()
{
    ToneSource source(4096, 1000.0, 250.0, 1.0f, 250.0, 1.0f, 4096);
    PeriodogramCalculator calculator(64);

    const std::vector<float> power = calculator.compute(source, 1000, 1);

    require(power.size() == 64, "periodogram did not return one value per FFT bin");
    require(peakBin(power) == 32 + 16, "a +250 Hz tone did not peak 16 bins above DC");
    require(std::abs(power[peakBin(power)] - -6.0f) < 0.3f,
            "a unit tone did not read about -6 dB, the spectrogram's Hann scale");
}

void test_uses_the_samples_around_the_requested_sample()
{
    ToneSource source(4096, 1000.0, 250.0, 1.0f, -250.0, 1.0f, 2048);
    PeriodogramCalculator calculator(64);

    const std::vector<float> before = calculator.compute(source, 1000, 1);
    const std::vector<float> after = calculator.compute(source, 3000, 1);

    require(peakBin(before) == 32 + 16, "periodogram before the switch showed the wrong tone");
    require(peakBin(after) == 32 - 16, "periodogram after the switch showed the wrong tone");
}

void test_averages_linear_power_across_consecutive_frames()
{
    // Two frames centred on sample 2048: the first holds the tone, the second silence.
    ToneSource source(4096, 1000.0, 250.0, 1.0f, 250.0, 0.0f, 2048);
    PeriodogramCalculator calculator(64);
    ToneSource steady(4096, 1000.0, 250.0, 1.0f, 250.0, 1.0f, 4096);
    const float single = calculator.compute(steady, 2048, 1)[48];

    const std::vector<float> averaged = calculator.compute(source, 2048, 2);

    require(std::abs((single - averaged[48]) - 3.01f) < 0.05f,
            "averaging a tone frame with a silent frame did not halve the power");
}

void test_near_the_end_uses_the_last_full_window()
{
    ToneSource source(1024, 1000.0, 250.0, 1.0f, 250.0, 1.0f, 1024);
    PeriodogramCalculator calculator(64);

    const std::vector<float> power = calculator.compute(source, 1023, 1);

    require(peakBin(power) == 32 + 16 && std::isfinite(power[peakBin(power)]),
            "the periodogram at the last sample was empty");
}

void test_past_the_end_reads_as_no_power()
{
    ToneSource source(1024, 1000.0, 250.0, 1.0f, 250.0, 1.0f, 1024);
    PeriodogramCalculator calculator(64);

    const std::vector<float> power = calculator.compute(source, 5000, 1);

    require(std::all_of(power.begin(), power.end(),
                        [](float value) { return std::isinf(value) && value < 0; }),
            "a periodogram past the end of the recording was not empty");
}

void test_clock_real_time_advances_by_the_sample_rate()
{
    PlaybackClock clock;
    clock.setLength(1000000);
    clock.setSampleRate(1000.0);
    clock.setPlaying(true);

    clock.advance(0.5);

    require(clock.position() == 500, "1x playback did not advance half a second of samples");
}

void test_clock_slow_speed_accumulates_fractional_samples()
{
    PlaybackClock clock;
    clock.setLength(1000000);
    clock.setSampleRate(1000.0);
    clock.setSpeed(0.001);
    clock.setPlaying(true);

    for (int tick = 0; tick < 30; ++tick)
        clock.advance(1.0 / 30.0);

    require(clock.position() == 1, "0.001x playback lost its fractional progress");
}

void test_clock_stops_at_the_end_without_loop()
{
    PlaybackClock clock;
    clock.setLength(1000);
    clock.setSampleRate(1000.0);
    clock.setPlaying(true);

    clock.advance(5.0);

    require(clock.position() == 999 && !clock.isPlaying(),
            "playback did not stop on the last sample");
}

void test_clock_wraps_to_the_start_with_loop()
{
    PlaybackClock clock;
    clock.setLength(1000);
    clock.setSampleRate(1000.0);
    clock.setLooping(true);
    clock.seek(900);
    clock.setPlaying(true);

    clock.advance(0.25);

    require(clock.position() == 150 && clock.isPlaying(),
            "looping playback did not wrap past the end");
}

void test_clock_play_at_the_end_restarts_from_the_beginning()
{
    PlaybackClock clock;
    clock.setLength(1000);
    clock.setSampleRate(1000.0);
    clock.seek(999);

    clock.setPlaying(true);

    require(clock.position() == 0 && clock.isPlaying(),
            "pressing play at the end did not restart from the beginning");
}

}

void test_speed_slider_ends_are_the_slowest_and_fastest_speeds()
{
    require(playbackSpeedAt(0) == 0.001, "the slider's left end was not 0.001x");
    require(playbackSpeedAt(playbackSpeedSteps) == 4.0, "the slider's right end was not 4x");
}

void test_speed_slider_lands_exactly_on_the_old_speeds()
{
    for (double speed : {4.0, 2.0, 1.0, 0.5, 0.1, 0.01, 0.001}) {
        require(playbackSpeedAt(playbackSpeedPosition(speed)) == speed,
                "a speed the dropdown offered could not be reached exactly on the slider");
    }
}

void test_speed_slider_reads_two_significant_figures()
{
    const double speed = playbackSpeedAt(713);

    require(speed == 0.37, "a slider position between the old speeds did not read as 0.37x");
}

void test_speed_slider_is_logarithmic_and_never_slows_to_the_right()
{
    require(std::abs(playbackSpeedPosition(0.1) - 555) <= 1,
            "0.1x did not sit where a log scale puts it");
    for (int position = 1; position <= playbackSpeedSteps; ++position) {
        require(playbackSpeedAt(position) >= playbackSpeedAt(position - 1),
                "moving the slider right slowed playback");
    }
}

void test_speeds_outside_the_slider_go_to_its_ends()
{
    require(playbackSpeedPosition(0.0001) == 0 && playbackSpeedPosition(10.0) == playbackSpeedSteps,
            "a speed outside the slider's range was not put at an end");
}

int main()
{
    try {
        test_tone_peaks_at_its_bin_with_dc_in_the_middle();
        test_uses_the_samples_around_the_requested_sample();
        test_averages_linear_power_across_consecutive_frames();
        test_near_the_end_uses_the_last_full_window();
        test_past_the_end_reads_as_no_power();
        test_clock_real_time_advances_by_the_sample_rate();
        test_clock_slow_speed_accumulates_fractional_samples();
        test_clock_stops_at_the_end_without_loop();
        test_clock_wraps_to_the_start_with_loop();
        test_clock_play_at_the_end_restarts_from_the_beginning();
        test_speed_slider_ends_are_the_slowest_and_fastest_speeds();
        test_speed_slider_lands_exactly_on_the_old_speeds();
        test_speed_slider_reads_two_significant_figures();
        test_speed_slider_is_logarithmic_and_never_slows_to_the_right();
        test_speeds_outside_the_slider_go_to_its_ends();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
