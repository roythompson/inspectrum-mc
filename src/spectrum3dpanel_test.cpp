/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrum3dpanel.h"
#include "spectrum3dview.h"

#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QImage>
#include <QMainWindow>
#include <QPainter>
#include <QSignalSpy>
#include <QThread>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

// Pumps events until condition holds or the time runs out.
bool waitFor(const std::function<bool()> &condition, int milliseconds = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < milliseconds)
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    return condition();
}

bool settle(int milliseconds)
{
    waitFor([] { return false; }, milliseconds);
    return true;
}

class SilentSource : public SampleSource<std::complex<float>>
{
public:
    explicit SilentSource(size_t length) : length(length) {}
    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t count) override
    {
        if (start + count > length)
            return nullptr;
        return std::unique_ptr<std::complex<float>[]>(new std::complex<float>[count]());
    }
    size_t count() override { return length; }
    double rate() override { return 1000.0; }
    float relativeBandwidth() override { return 1.0f; }

private:
    size_t length;
};

struct Fixture
{
    QMainWindow window;
    Spectrum3DPanel *panel;

    explicit Fixture(size_t length = 1000000)
    {
        panel = new Spectrum3DPanel(QStringLiteral("3D Spectrum"), &window);
        panel->setChannels({{std::make_shared<SilentSource>(length), QStringLiteral("A")},
                            {std::make_shared<SilentSource>(length), QStringLiteral("B")}});
        panel->setFFTSize(1024);
        panel->setVisibleRange(0, 100000);
        window.setCentralWidget(new QWidget);
        window.addDockWidget(Qt::RightDockWidgetArea, panel);
        window.show();
    }
};

void test_a_burst_of_range_changes_builds_one_grid()
{
    Fixture fixture;
    waitFor([&] { return !fixture.panel->isBuilding(); });
    settle(400);
    QSignalSpy requests(fixture.panel, &Spectrum3DPanel::gridRequested);

    // A drag delivers a range change about every 20 ms.
    for (quint64 start = 0; start < 50000; start += 10000) {
        fixture.panel->setVisibleRange(start, start + 100000);
        settle(20);
    }
    settle(600);

    require(requests.count() == 1, "panning built more than one grid");
    require(requests.last().at(1).toULongLong() == 40000,
            "the grid was not built for where the pan stopped");
}

void test_fft_size_change_rebuilds_with_the_new_size()
{
    Fixture fixture;
    settle(400);
    QSignalSpy requests(fixture.panel, &Spectrum3DPanel::gridRequested);

    fixture.panel->setFFTSize(2048);

    require(waitFor([&] { return requests.count() == 1; }), "a new FFT size did not rebuild");
    require(requests.last().at(3).toInt() == 2048, "the rebuild did not use the new FFT size");
}

void test_choosing_a_channel_builds_that_channel()
{
    Fixture fixture;
    settle(400);
    QSignalSpy requests(fixture.panel, &Spectrum3DPanel::gridRequested);
    auto *channels = fixture.panel->findChild<QComboBox *>(QStringLiteral("spectrum3dChannel"));
    require(channels && channels->count() == 2, "the panel did not list both channels");

    channels->setCurrentIndex(1);

    require(waitFor([&] { return requests.count() == 1; }), "choosing a channel did not rebuild");
    require(requests.last().at(0).toInt() == 1, "the rebuild was not for the chosen channel");
}

void test_hidden_panel_builds_nothing_until_shown()
{
    Fixture fixture;
    settle(400);
    fixture.panel->hide();
    QSignalSpy requests(fixture.panel, &Spectrum3DPanel::gridRequested);

    fixture.panel->setVisibleRange(5000, 105000);
    settle(400);
    const int whileHidden = requests.count();
    fixture.panel->show();

    require(whileHidden == 0, "a hidden panel built a grid");
    require(waitFor([&] { return requests.count() == 1; }), "showing the panel did not build");
    require(requests.last().at(1).toULongLong() == 5000, "showing built a stale range");
}

// Silent below loudFrom, a +250 Hz tone from there on. Reads longer than an FFT take a while,
// in proportion to their length, so a full build is slow enough to watch, a longer window's
// slower still, while the per-line preview stays quick.
class SlowBlockSource : public SampleSource<std::complex<float>>
{
public:
    SlowBlockSource(size_t length, size_t loudFrom) : length(length), loudFrom(loudFrom) {}
    // The panel's thread count; scaling by it keeps a build's wall time the same on any machine.
    const int builderThreads = std::max(1, QThread::idealThreadCount() - 1);
    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t count) override
    {
        if (start + count > length)
            return nullptr;
        if (count > 4096)
            std::this_thread::sleep_for(std::chrono::milliseconds(count / 600 * builderThreads / 17));
        std::unique_ptr<std::complex<float>[]> samples(new std::complex<float>[count]());
        for (size_t index = 0; index < count; ++index) {
            const size_t sample = start + index;
            if (sample >= loudFrom)
                samples[index] = std::polar(1.0f, static_cast<float>(M_PI / 2.0 * (sample % 4)));
        }
        return samples;
    }
    size_t count() override { return length; }
    double rate() override { return 1000.0; }
    float relativeBandwidth() override { return 1.0f; }

private:
    size_t length;
    size_t loudFrom;
};

// Every badge text shown until the build settles on MAX HOLD, in order, without repeats.
QStringList badgeTextsUntilMaxHold(Spectrum3DPanel *panel)
{
    auto *badge = panel->findChild<QLabel *>(QStringLiteral("spectrum3dBadge"));
    require(badge != nullptr, "the panel had no badge");
    QStringList seen;
    const bool settled = waitFor([&] {
        if (seen.isEmpty() || seen.last() != badge->text())
            seen << badge->text();
        return !panel->isBuilding() && badge->text() == "MAX HOLD";
    }, 15000);
    require(settled, "the build never settled at MAX HOLD");
    return seen;
}

void test_a_big_window_shows_sampled_then_fills_in_to_max_hold()
{
    Fixture fixture(20000000);
    waitFor([&] { return !fixture.panel->isBuilding(); });
    fixture.panel->setChannels({{std::make_shared<SlowBlockSource>(20000000, 0), QStringLiteral("A")}});

    fixture.panel->setVisibleRange(0, 20000000);
    const QStringList seen = badgeTextsUntilMaxHold(fixture.panel);

    require(seen.last() == "MAX HOLD", "the big window never reached MAX HOLD");
    const int preview = seen.indexOf("SAMPLED");
    require(preview >= 0, "the big window showed no SAMPLED preview");
    bool counted = false;
    for (int index = preview + 1; index < seen.size() - 1; ++index) {
        const QString &text = seen[index];
        const int percent = text.mid(QStringLiteral("SAMPLED ").size()).chopped(1).toInt();
        counted = counted || (text.startsWith("SAMPLED ") && text.endsWith("%") && percent > 0 && percent < 100);
    }
    require(counted, "the badge did not count rows while filling in");
}

void test_a_small_window_goes_straight_to_max_hold()
{
    Fixture fixture(20000000);
    waitFor([&] { return !fixture.panel->isBuilding(); });
    fixture.panel->setChannels({{std::make_shared<SlowBlockSource>(20000000, 0), QStringLiteral("A")}});

    fixture.panel->setVisibleRange(0, 300000);
    const QStringList seen = badgeTextsUntilMaxHold(fixture.panel);

    require(seen.last() == "MAX HOLD", "the small window never reached MAX HOLD");
    for (const QString &text : seen)
        require(!text.startsWith("SAMPLED"), "the small window showed SAMPLED");
    // Sample 250000 lies outside the first window, so only the new grid can describe it.
    auto *readout = fixture.panel->findChild<QLabel *>(QStringLiteral("spectrum3dHover"));
    fixture.panel->showSpectrogramHover(0, 250000, 250.0, true);
    require(readout->text() != "—", "the small window's grid was never shown");
}

void test_moving_the_window_while_filling_in_keeps_no_old_rows()
{
    Fixture fixture(20000000);
    waitFor([&] { return !fixture.panel->isBuilding(); });
    fixture.panel->setChannels({{std::make_shared<SlowBlockSource>(20000000, 10000000), QStringLiteral("A")}});
    auto *badge = fixture.panel->findChild<QLabel *>(QStringLiteral("spectrum3dBadge"));
    auto *readout = fixture.panel->findChild<QLabel *>(QStringLiteral("spectrum3dHover"));
    fixture.panel->setVisibleRange(0, 20000000);
    require(waitFor([&] { return badge->text().endsWith("%"); }, 15000), "the big window never filled in");
    // Every row of the new window is silent, and its grid has the old one's 512 by 1024 shape.
    const auto showsOnlySilence = [&] {
        for (quint64 sample = 100; sample < 5000000; sample += 20000) {
            fixture.panel->showSpectrogramHover(0, sample, 250.0, true);
            if (!readout->text().endsWith("— dB")) {
                std::cerr << sample << ": " << readout->text().toStdString() << std::endl;
                return false;
            }
        }
        return true;
    };

    fixture.panel->setVisibleRange(0, 5000000);
    bool silentThroughout = true;
    QStringList seen;
    const bool finished = waitFor([&] {
        silentThroughout = showsOnlySilence() && silentThroughout;
        if (seen.isEmpty() || seen.last() != badge->text())
            seen << badge->text();
        return !fixture.panel->isBuilding() && badge->text() == "MAX HOLD";
    }, 15000);
    settle(1500);

    require(finished, "the new window never reached MAX HOLD");
    require(silentThroughout && showsOnlySilence(), "a row from the old window was on the new surface");
    require(seen.contains("SAMPLED"), "the badge did not restart at SAMPLED for the new window");
}

// The default fixture's grid: 195 rows of about 513 samples at 1000 Hz, 1024 bins over ±500 Hz.
QLabel *hoverLabelOnceBuilt(Fixture &fixture)
{
    auto *label = fixture.panel->findChild<QLabel *>(QStringLiteral("spectrum3dHover"));
    require(label != nullptr, "the panel had no hover readout");
    require(waitFor([&] { return !fixture.panel->isBuilding(); }) && settle(300), "no grid was built");
    return label;
}

void test_hover_reports_the_cell_under_the_pointer()
{
    Fixture fixture;
    QLabel *label = hoverLabelOnceBuilt(fixture);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();

    emit view->hoverChanged(true, 0, 768);

    require(label->text() == "+0.000250 MHz   0.256410 s   — dB",
            "the readout did not name the hovered cell's frequency, time and power");
}

void test_leaving_the_surface_clears_the_readout()
{
    Fixture fixture;
    QLabel *label = hoverLabelOnceBuilt(fixture);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();
    emit view->hoverChanged(true, 0, 768);

    emit view->hoverChanged(false, 0, 0);

    require(label->text() == "—", "leaving the surface left a stale readout");
}

void test_absolute_frequency_uses_the_override_centre()
{
    Fixture fixture;
    QLabel *label = hoverLabelOnceBuilt(fixture);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();

    fixture.panel->setFrequencyOverride(900e6, true);
    fixture.panel->setAbsoluteFrequency(true);
    emit view->hoverChanged(true, 0, 768);

    require(label->text().startsWith("900.000250 MHz"),
            "absolute frequency did not add the override centre");
}

void test_overlay_names_the_channel_shown()
{
    Fixture fixture;
    hoverLabelOnceBuilt(fixture);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();
    require(view->axesScene().channelLabel == "A", "the overlay did not name channel A");
    auto *channels = fixture.panel->findChild<QComboBox *>(QStringLiteral("spectrum3dChannel"));

    channels->setCurrentIndex(1);
    waitFor([&] { return !fixture.panel->isBuilding(); });
    settle(300);

    require(view->axesScene().channelLabel == "B", "the overlay still named channel A after choosing B");
}

// Whether anything is painted in the top-left corner where the channel label goes.
bool paintsInTopLeft(const QString &channelLabel)
{
    SpectrumAxesScene scene;
    scene.valid = true;
    scene.axes = {0.0, 1.0, -500.0, 500.0, 10, 10};
    scene.channelLabel = channelLabel;
    QImage image(400, 300, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    SpectrumCamera camera;
    paintSpectrumAxes(painter, image.size(), camera.viewProjection(400.0f / 300.0f), camera.eye(), scene);
    painter.end();
    for (int y = 0; y < 30; ++y)
        for (int x = 0; x < 120; ++x)
            if (qAlpha(image.pixel(x, y)) > 0)
                return true;
    return false;
}

void test_channel_label_is_painted_only_when_there_is_one()
{
    require(!paintsInTopLeft(QString()), "the top-left corner was painted with no channel label");
    require(paintsInTopLeft(QStringLiteral("feed0001")), "the channel label was not painted");
}

void test_hover_reports_the_point_for_the_2d_crosshair()
{
    Fixture fixture;
    hoverLabelOnceBuilt(fixture);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();
    QSignalSpy points(fixture.panel, &Spectrum3DPanel::hoverPointChanged);

    emit view->hoverChanged(true, 0, 768);
    emit view->hoverChanged(false, 0, 0);

    require(points.size() == 2, "the panel did not report the hovered point and its end");
    const QList<QVariant> hovered = points.at(0);
    require(hovered.at(0).toInt() == 0 && hovered.at(1).toULongLong() == 256
                && std::abs(hovered.at(2).toDouble() - 250.48828125) < 1e-6 && hovered.at(3).toBool(),
            "the hovered point was not channel 0, sample 256, +250.488 Hz");
    require(!points.at(1).at(3).toBool(), "leaving the surface did not end the crosshair");
}

void test_spectrogram_hover_marks_the_cell_in_3d()
{
    Fixture fixture;
    QLabel *label = hoverLabelOnceBuilt(fixture);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();
    QSignalSpy points(fixture.panel, &Spectrum3DPanel::hoverPointChanged);

    fixture.panel->showSpectrogramHover(0, 256, 250.48828125, true);

    const SpectrumAxesScene &scene = view->axesScene();
    require(scene.hasMarker && std::abs(scene.marker.x() - 768.5f / 1024) < 1e-6f
                && std::abs(scene.marker.z() - 0.5f / 195) < 1e-6f,
            "the 3D marker was not on row 0, column 768");
    require(label->text() == "+0.000250 MHz   0.256410 s   — dB",
            "the readout did not describe the spectrogram's hovered point");
    require(points.isEmpty(), "a spectrogram hover was sent back to the spectrogram as a crosshair");
}

void test_spectrogram_hover_on_another_channel_marks_nothing()
{
    Fixture fixture;
    hoverLabelOnceBuilt(fixture);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();

    fixture.panel->showSpectrogramHover(1, 256, 250.48828125, true);

    require(!view->axesScene().hasMarker, "a hover on channel B was marked on channel A's surface");
}

void test_spectrogram_hover_outside_the_window_marks_nothing()
{
    Fixture fixture;
    QLabel *label = hoverLabelOnceBuilt(fixture);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();

    fixture.panel->showSpectrogramHover(0, 150000, 250.48828125, true);

    require(!view->axesScene().hasMarker, "a hover after the 3D window was marked on it");
    require(label->text() == "—", "a hover after the 3D window was given a readout");
}

void test_spectrogram_hover_ending_clears_the_marker()
{
    Fixture fixture;
    QLabel *label = hoverLabelOnceBuilt(fixture);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();
    fixture.panel->showSpectrogramHover(0, 256, 250.48828125, true);

    fixture.panel->showSpectrogramHover(-1, 0, 0.0, false);

    require(!view->axesScene().hasMarker && label->text() == "—",
            "the marker or readout stayed after the spectrogram hover ended");
}

void test_readout_follows_the_spectrogram_point_into_a_new_grid()
{
    Fixture fixture;
    QLabel *readout = hoverLabelOnceBuilt(fixture);
    // +250 Hz is column 768 of 1024 (centre +250.49 Hz), and column 192 of 256 (centre +251.95 Hz).
    fixture.panel->showSpectrogramHover(0, 50000, 250.0, true);
    require(readout->text().startsWith("+0.000250 MHz"), "the readout did not describe the hovered cell");

    fixture.panel->setFFTSize(256);
    require(waitFor([&] { return !fixture.panel->isBuilding(); }) && settle(300), "no grid was rebuilt");

    if (!readout->text().startsWith("+0.000252 MHz")) {
        std::cerr << readout->text().toStdString() << std::endl;
        require(false, "the readout still described a cell of the old grid");
    }
}

void test_refined_heights_move_the_marker()
{
    Spectrum3DView view;
    view.setPowerRange(-100, 0);
    view.setHeightScale(1.0f);
    view.setGrid(2, 2, {-100.0f, -100.0f, -100.0f, -100.0f});
    view.setMarkerCell(true, 0, 0);
    const float before = view.axesScene().marker.y();

    view.setCells({0.0f, 0.0f, 0.0f, 0.0f});

    require(view.axesScene().hasMarker, "refining the heights dropped the marker");
    require(view.axesScene().marker.y() > before + 0.5f, "the marker stayed at the old height");
}

}

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    try {
        test_a_burst_of_range_changes_builds_one_grid();
        test_fft_size_change_rebuilds_with_the_new_size();
        test_choosing_a_channel_builds_that_channel();
        test_hidden_panel_builds_nothing_until_shown();
        test_a_big_window_shows_sampled_then_fills_in_to_max_hold();
        test_a_small_window_goes_straight_to_max_hold();
        test_moving_the_window_while_filling_in_keeps_no_old_rows();
        test_hover_reports_the_cell_under_the_pointer();
        test_leaving_the_surface_clears_the_readout();
        test_absolute_frequency_uses_the_override_centre();
        test_overlay_names_the_channel_shown();
        test_channel_label_is_painted_only_when_there_is_one();
        test_hover_reports_the_point_for_the_2d_crosshair();
        test_spectrogram_hover_marks_the_cell_in_3d();
        test_spectrogram_hover_on_another_channel_marks_nothing();
        test_spectrogram_hover_outside_the_window_marks_nothing();
        test_spectrogram_hover_ending_clears_the_marker();
        test_readout_follows_the_spectrogram_point_into_a_new_grid();
        test_refined_heights_move_the_marker();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
