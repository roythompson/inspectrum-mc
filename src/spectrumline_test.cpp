/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrogramcolormap.h"
#include "spectrumline.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

// A unit tone at +250 Hz, sounding only in [burstStart, burstEnd).
class ToneSource : public SampleSource<std::complex<float>>
{
public:
    ToneSource(size_t burstStart, size_t burstEnd) : burstStart(burstStart), burstEnd(burstEnd) {}
    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t length) override
    {
        if (start + length > count())
            return nullptr;
        std::unique_ptr<std::complex<float>[]> samples(new std::complex<float>[length]());
        for (size_t index = 0; index < length; ++index) {
            const size_t sample = start + index;
            if (sample >= burstStart && sample < burstEnd)
                samples[index] = std::polar(1.0f, static_cast<float>(
                    M_PI / 2.0 * static_cast<double>(sample % 4)));
        }
        return samples;
    }
    size_t count() override { return 100000; }
    double rate() override { return 1000.0; }
    float relativeBandwidth() override { return 1.0f; }

private:
    size_t burstStart;
    size_t burstEnd;
};

// Bin 768 of a 1024-point FFT at 1000 Hz is +250 Hz; bin 256 is -250 Hz.
std::vector<float> lineAt(ToneSource &source, size_t sample)
{
    FFT fft(1024, FFTW_ESTIMATE);
    const std::vector<float> window = hannWindow(1024);
    std::vector<float> line(1024);
    computeSpectrumLine(source, fft, window.data(), 1024, sample, line.data());
    return line;
}

void test_unit_tone_reads_its_windowed_power_in_its_bin()
{
    ToneSource tone(0, 100000);

    const std::vector<float> line = lineAt(tone, 5000);

    // A unit tone through a Hann window reads 20·log10(0.5) dB.
    require(std::abs(line[768] - -6.02f) < 0.05f, "the tone's bin did not read -6.02 dB");
    require(line[256] < -100.0f, "the opposite frequency was not silent");
}

void test_line_is_centred_on_its_sample()
{
    ToneSource burst(10000 - 512, 10000 + 512);

    const std::vector<float> centred = lineAt(burst, 10000);
    const std::vector<float> after = lineAt(burst, 11024);

    require(std::abs(centred[768] - -6.02f) < 0.05f,
            "the FFT centred on the burst did not hear all of it");
    require(after[768] < -100.0f, "the FFT one window later still heard the burst");
}

void test_samples_past_the_end_read_minus_infinity()
{
    ToneSource tone(0, 100000);

    const std::vector<float> line = lineAt(tone, 100000);

    require(std::isinf(line[0]) && line[0] < 0.0f && std::isinf(line[1023]),
            "an FFT past the end of the recording was not minus infinity");
}

void test_default_colormap_runs_from_bright_red_to_black()
{
    const std::array<QRgb, 256> colormap = spectrogramColormap(QColor());

    require(colormap[0] == QColor::fromHsvF(0.0f, 1.0f, 1.0f).rgba(),
            "the strongest power was not bright red");
    require(QColor(colormap[255]).valueF() < 0.01f, "the weakest power was not black");
}

void test_tinted_colormap_keeps_the_tint_hue()
{
    const QColor tint = QColor::fromHsvF(0.6f, 0.8f, 0.9f);

    const std::array<QRgb, 256> colormap = spectrogramColormap(tint);

    require(std::abs(QColor(colormap[0]).hsvHueF() - 0.6f) < 0.01f
            && std::abs(QColor(colormap[0]).valueF() - 0.9f) < 0.01f,
            "the tinted colormap did not start at the tint");
    require(QColor(colormap[255]).valueF() < 0.01f, "the tinted colormap did not end at black");
}

}

int main()
{
    try {
        test_unit_tone_reads_its_windowed_power_in_its_bin();
        test_line_is_centred_on_its_sample();
        test_samples_past_the_end_read_minus_infinity();
        test_default_colormap_runs_from_bright_red_to_black();
        test_tinted_colormap_keeps_the_tint_hue();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
