/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "plotview.h"

#include <iostream>
#include <stdexcept>
#include <QApplication>
#include <QImage>
#include <QMouseEvent>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

class SilentSource : public SampleSource<std::complex<float>>
{
public:
    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t length) override
    {
        if (start + length > count())
            return nullptr;
        return std::unique_ptr<std::complex<float>[]>(new std::complex<float>[length]());
    }
    size_t count() override { return 2000000; }
    double rate() override { return 1000.0; }
    float relativeBandwidth() override { return 1.0f; }
};

struct Point
{
    quint64 sample = 0;
    double frequencyHz = 0.0;
};

// The 2D view's own hover reading at a pixel, so the test needs no knowledge of its scales.
Point hoverAt(PlotView &view, QPoint pixel)
{
    Point point;
    bool valid = false;
    auto connection = QObject::connect(&view, &PlotView::hoverPositionChanged,
                                       [&](quint64 sample, double, double frequency, QString,
                                           bool isValid, double) {
                                           point = {sample, frequency};
                                           valid = isValid;
                                       });
    QMouseEvent move(QEvent::MouseMove, QPointF(pixel), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &move);
    QObject::disconnect(connection);
    require(valid, "the 2D view gave no hover reading to aim the crosshair with");
    return point;
}

// The brightest pixel within one pixel of the given one.
int lightnessNear(const QImage &image, QPoint pixel)
{
    int brightest = 0;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            brightest = std::max(brightest, image.pixelColor(pixel + QPoint(dx, dy)).lightness());
    return brightest;
}

QImage paintedViewport(PlotView &view)
{
    QApplication::processEvents();
    return view.viewport()->grab().toImage();
}

void test_crosshair_crosses_at_the_hovered_point()
{
    auto source = std::make_shared<SilentSource>();
    PlotView view(source);
    view.setSampleRate(1000.0);
    view.resize(900, 700);
    view.show();
    view.setFFTAndZoom(1024, 1, 1);
    const QPoint pixel(300, 250);
    const Point point = hoverAt(view, pixel);
    require(lightnessNear(paintedViewport(view), pixel) < 100, "the silent spectrogram was not dark");

    view.setCrosshair(0, point.sample, point.frequencyHz, true);
    const QImage image = paintedViewport(view);

    require(lightnessNear(image, pixel) > 150, "no crosshair where the point is");
    require(lightnessNear(image, pixel + QPoint(0, 80)) > 150, "no vertical line through the point's time");
    require(lightnessNear(image, pixel + QPoint(300, 0)) > 150, "no horizontal line through the point's frequency");
}

void test_crosshair_goes_away_when_the_hover_ends()
{
    auto source = std::make_shared<SilentSource>();
    PlotView view(source);
    view.setSampleRate(1000.0);
    view.resize(900, 700);
    view.show();
    view.setFFTAndZoom(1024, 1, 1);
    const QPoint pixel(300, 250);
    const Point point = hoverAt(view, pixel);
    view.setCrosshair(0, point.sample, point.frequencyHz, true);

    view.setCrosshair(0, 0, 0.0, false);
    const QImage image = paintedViewport(view);

    require(lightnessNear(image, pixel + QPoint(300, 0)) < 100, "the crosshair stayed after the hover ended");
}

void test_crosshair_is_drawn_on_its_own_channel_only()
{
    auto first = std::make_shared<SilentSource>();
    auto second = std::make_shared<SilentSource>();
    PlotView view(first);
    view.setChannels({{first, QStringLiteral("A")}, {second, QStringLiteral("B")}});
    view.setSampleRate(1000.0);
    view.resize(900, 700);
    view.show();
    view.setFFTAndZoom(1024, 1, 1);
    const QPoint pixel(300, 250);
    const Point point = hoverAt(view, pixel);

    view.setCrosshair(1, point.sample, point.frequencyHz, true);
    const QImage image = paintedViewport(view);

    require(lightnessNear(image, pixel + QPoint(300, 0)) < 100,
            "the crosshair for channel B was drawn on channel A");
}

struct ChannelHover
{
    int channel = -1;
    quint64 sample = 0;
    double frequencyOffsetHz = 0.0;
    bool valid = false;
};

void test_hover_names_the_channel_and_frequency_offset_under_the_pointer()
{
    auto first = std::make_shared<SilentSource>();
    auto second = std::make_shared<SilentSource>();
    PlotView view(first);
    view.setChannels({{first, QStringLiteral("A")}, {second, QStringLiteral("B")}});
    view.setSampleRate(1000.0);
    view.resize(900, 2300);
    view.show();
    view.setFFTAndZoom(1024, 1, 1);
    QApplication::processEvents();
    ChannelHover latest;
    QObject::connect(&view, &PlotView::channelHoverChanged,
                     [&](int channel, quint64 sample, double offsetHz, bool valid) {
                         latest = {channel, sample, offsetHz, valid};
                     });
    bool sawFirst = false;
    bool sawSecond = false;
    bool matched = true;

    for (int y = 0; y < view.viewport()->height(); y += 5) {
        latest = ChannelHover();
        const QPoint pixel(300, y);
        QMouseEvent move(QEvent::MouseMove, QPointF(pixel), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(view.viewport(), &move);
        if (!latest.valid)
            continue;
        sawFirst |= latest.channel == 0;
        sawSecond |= latest.channel == 1;
        const Point point = hoverAt(view, pixel);
        matched &= latest.sample == point.sample && latest.frequencyOffsetHz == point.frequencyHz;
    }

    require(sawFirst && sawSecond, "hovering down the view did not name both channels");
    require(matched, "the channel hover did not agree with the hover readout's sample and frequency");
}

void test_hover_off_the_plots_ends_the_channel_hover()
{
    auto source = std::make_shared<SilentSource>();
    PlotView view(source);
    view.setSampleRate(1000.0);
    view.resize(900, 700);
    view.show();
    view.setFFTAndZoom(1024, 1, 1);
    hoverAt(view, QPoint(300, 250));
    ChannelHover latest;
    latest.valid = true;
    QObject::connect(&view, &PlotView::channelHoverChanged,
                     [&](int channel, quint64 sample, double offsetHz, bool valid) {
                         latest = {channel, sample, offsetHz, valid};
                     });

    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(view.viewport(), &leave);

    require(!latest.valid, "leaving the view did not end the channel hover");
}

}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    try {
        test_crosshair_crosses_at_the_hovered_point();
        test_crosshair_goes_away_when_the_hover_ends();
        test_crosshair_is_drawn_on_its_own_channel_only();
        test_hover_names_the_channel_and_frequency_offset_under_the_pointer();
        test_hover_off_the_plots_ends_the_channel_hover();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
