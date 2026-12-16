/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrum3dpanel.h"
#include "playbackclock.h"
#include "spectrum3dview.h"

#include <QApplication>
#include <QComboBox>
#include <QSlider>
#include <QToolButton>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QImage>
#include <QMainWindow>
#include <QPainter>
#include <QSignalSpy>
#include <QScreen>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QScrollBar>
#include <QThread>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <new>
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

    emit view->hoverChanged(true, 0, 0, 768);

    require(label->text() == "+0.000250 MHz   0.256410 s   — dB",
            "the readout did not name the hovered cell's frequency, time and power");
}

void test_leaving_the_surface_clears_the_readout()
{
    Fixture fixture;
    QLabel *label = hoverLabelOnceBuilt(fixture);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();
    emit view->hoverChanged(true, 0, 0, 768);

    emit view->hoverChanged(false, 0, 0, 0);

    require(label->text() == "—", "leaving the surface left a stale readout");
}

void test_absolute_frequency_uses_the_override_centre()
{
    Fixture fixture;
    QLabel *label = hoverLabelOnceBuilt(fixture);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();

    fixture.panel->setFrequencyOverride(900e6, true);
    fixture.panel->setAbsoluteFrequency(true);
    emit view->hoverChanged(true, 0, 0, 768);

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

    emit view->hoverChanged(true, 0, 0, 768);
    emit view->hoverChanged(false, 0, 0, 0);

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
    view.setGrid(0, 2, 2, {-100.0f, -100.0f, -100.0f, -100.0f});
    view.setMarkerCell(true, 0, 0, 0);
    const float before = view.axesScene().marker.y();

    view.setCells(0, {0.0f, 0.0f, 0.0f, 0.0f});

    require(view.axesScene().hasMarker, "refining the heights dropped the marker");
    require(view.axesScene().marker.y() > before + 0.5f, "the marker stayed at the old height");
}

void test_switching_to_stacked_lowers_the_camera_and_back_restores_it()
{
    Spectrum3DView view;
    view.setSurfaceCount(3);

    view.setLayout(SpectrumLayout::Stacked);
    const float stackedPitch = view.currentCamera().pitchDegrees;
    view.setLayout(SpectrumLayout::SideBySide);

    require(stackedPitch == stackedPitchDegrees, "switching to Stacked did not lower the camera");
    require(view.currentCamera().pitchDegrees == SpectrumCamera().pitchDegrees,
            "leaving Stacked did not return to the starting view");
}

void test_reset_while_stacked_keeps_the_stacked_view()
{
    Spectrum3DView view;
    view.setSurfaceCount(2);
    view.setLayout(SpectrumLayout::Stacked);
    view.setLayout(SpectrumLayout::Stacked);

    view.resetCamera();

    require(view.currentCamera().pitchDegrees == stackedPitchDegrees, "Reset while stacked left the stacked view");
}

void test_a_taller_stack_is_framed_again()
{
    Spectrum3DView view;
    view.resize(800, 600);
    view.setSurfaceCount(3);
    view.setLayout(SpectrumLayout::Stacked);

    view.setHeightScale(1.0f);

    require(std::abs(view.currentCamera().distance - stackedCamera(3, 1.0f, 800.0f / 600.0f).distance) < 1e-4f,
            "raising the Height while stacked left the camera framing the shorter stack");
}

void test_side_by_side_gives_each_surface_its_own_slot()
{
    Spectrum3DView view;
    view.setSurfaceCount(2);

    view.setLayout(SpectrumLayout::SideBySide);

    require(view.placement(1).boxMin.x() > view.placement(0).boxMax.x() + 0.05f,
            "the second surface did not sit to the right of the first, with a gap");
}

void test_a_marker_on_one_surface_is_not_drawn_on_another()
{
    Spectrum3DView view;
    view.setSurfaceCount(2);
    view.setLayout(SpectrumLayout::Stacked);
    view.setGrid(0, 2, 2, {-100.0f, -100.0f, -100.0f, -100.0f});
    view.setGrid(1, 2, 2, {-100.0f, -100.0f, -100.0f, -100.0f});
    view.setMarkerCell(true, 0, 1, 0);

    view.setMarkerCell(true, 1, 1, 0);

    require(view.axesScene(1).hasMarker && !view.axesScene(0).hasMarker,
            "the marker was not on the second surface alone");
}

void hoverAt(Spectrum3DView *view, QPointF pixel)
{
    QMouseEvent move(QEvent::MouseMove, pixel, view->mapToGlobal(pixel), Qt::NoButton, Qt::NoButton,
                     Qt::NoModifier);
    QApplication::sendEvent(view, &move);
}

// The pixel a point of a placed surface projects to.
QPointF pixelOf(const Spectrum3DView &view, int surface, QVector3D point)
{
    const QVector4D clip = view.currentCamera().viewProjection(float(view.width()) / view.height())
        * view.placement(surface).model * QVector4D(point, 1.0f);
    return {(clip.x() / clip.w() + 1.0) / 2.0 * view.width(), (1.0 - clip.y() / clip.w()) / 2.0 * view.height()};
}

void test_hovering_a_side_by_side_surface_names_it()
{
    QMainWindow window;
    auto *view = new Spectrum3DView;
    window.setCentralWidget(view);
    window.resize(800, 600);
    window.show();
    settle(100);
    view->setPowerRange(-100, 0);
    view->setSurfaceCount(2);
    view->setLayout(SpectrumLayout::SideBySide);
    const std::vector<float> floor(16 * 16, -100.0f);
    view->setGrid(0, 16, 16, floor);
    view->setGrid(1, 16, 16, floor);
    QSignalSpy hovers(view, &Spectrum3DView::hoverChanged);

    hoverAt(view, pixelOf(*view, 1, {3.5f / 16, 0.0f, 9.5f / 16}));

    require(hovers.count() >= 1 && hovers.last().at(0).toBool() && hovers.last().at(1).toInt() == 1,
            "hovering the right-hand surface did not name it");
    require(hovers.last().at(2).toInt() == 9 && hovers.last().at(3).toInt() == 3,
            "hovering the right-hand surface did not name the cell under the pointer");
}

void test_single_hovers_and_draws_only_the_first_surface()
{
    QMainWindow window;
    auto *view = new Spectrum3DView;
    window.setCentralWidget(view);
    window.resize(800, 600);
    window.show();
    settle(100);
    view->setPowerRange(-100, 0);
    view->setSurfaceCount(2);
    view->setGrid(0, 16, 16, std::vector<float>(16 * 16, -100.0f));
    // Higher than the first, so a pointer would meet it first if it were there.
    view->setGrid(1, 16, 16, std::vector<float>(16 * 16, 0.0f));
    QSignalSpy hovers(view, &Spectrum3DView::hoverChanged);

    hoverAt(view, pixelOf(*view, 0, {0.5f, 0.0f, 0.5f}));

    require(view->layout() == SpectrumLayout::Single && hovers.count() >= 1
                && hovers.last().at(1).toInt() == 0,
            "Single did not hover the first surface");
    require(view->placement(1).model.isIdentity() && view->placement(0).model.isIdentity(),
            "Single moved a surface off the unit square");
}


// Silent below loudFrom, a +250 Hz tone from there on, read at full speed.
class ToneFromSource : public SampleSource<std::complex<float>>
{
public:
    ToneFromSource(size_t length, size_t loudFrom) : length(length), loudFrom(loudFrom) {}
    std::atomic<size_t> samplesRead{0};
    std::atomic<bool> failing{false};
    std::atomic<int> failedReads{0};
    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t count) override
    {
        if (failing) {
            ++failedReads;
            throw std::bad_alloc();
        }
        if (start + count > length)
            return nullptr;
        samplesRead += count;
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

// A 100000-sample window at FFT 1024 plays as 195 rows of 512 samples (0.512 s at 1000 Hz).
struct PlaybackFixture : Fixture
{
    std::shared_ptr<ToneFromSource> source;

    explicit PlaybackFixture(size_t loudFrom = 500000)
        : Fixture(2000000), source(std::make_shared<ToneFromSource>(2000000, loudFrom))
    {
        panel->setChannels({{source, QStringLiteral("A")}});
        require(waitFor([&] { return !panel->isBuilding(); }) && settle(300), "no grid was built");
    }

    const SpectrumGridAxes &axes() const { return panel->findChild<Spectrum3DView *>()->axesScene().axes; }

    void play(quint64 sample)
    {
        panel->setPlayhead(sample, true);
        require(waitFor([&] { return !panel->isBuilding(); }), "a playing frame never finished");
    }

    // The readout at a sample of the window: "— dB" for silence or a row not yet played.
    QString readoutAt(quint64 sample)
    {
        panel->showSpectrogramHover(0, sample, 250.0, true);
        return panel->findChild<QLabel *>(QStringLiteral("spectrum3dHover"))->text();
    }
};

bool near(double value, double expected, double tolerance)
{
    return std::abs(value - expected) <= tolerance;
}

// Channel A is loud throughout, B silent, and C loud from sample 50000.
struct ThreeChannelFixture
{
    QMainWindow window;
    Spectrum3DPanel *panel;
    Spectrum3DView *view;
    std::vector<std::shared_ptr<ToneFromSource>> sources;

    ThreeChannelFixture()
        : sources{std::make_shared<ToneFromSource>(2000000, 0), std::make_shared<ToneFromSource>(2000000, 2000000),
                  std::make_shared<ToneFromSource>(2000000, 50000)}
    {
        panel = new Spectrum3DPanel(QStringLiteral("3D Spectrum"), &window);
        panel->setChannels({{sources[0], QStringLiteral("A")},
                            {sources[1], QStringLiteral("B")},
                            {sources[2], QStringLiteral("C")}});
        panel->setFFTSize(1024);
        panel->setVisibleRange(0, 100000);
        window.setCentralWidget(new QWidget);
        window.addDockWidget(Qt::RightDockWidgetArea, panel);
        window.show();
        view = panel->findChild<Spectrum3DView *>();
        require(waitFor([&] { return !panel->isBuilding(); }) && settle(300), "no grid was built");
    }

    QComboBox *layoutBox() const { return panel->findChild<QComboBox *>(QStringLiteral("spectrum3dLayout")); }
    QComboBox *channelBox() const { return panel->findChild<QComboBox *>(QStringLiteral("spectrum3dChannel")); }

    void waitUntilBuilt()
    {
        require(waitFor([&] { return !panel->isBuilding(); }) && settle(300), "the surfaces never finished");
    }

    // 0 Single, 1 Side by side, 2 Stacked.
    void choose(int layout)
    {
        require(layoutBox() != nullptr, "the panel has no Layout control");
        layoutBox()->setCurrentIndex(layout);
        waitUntilBuilt();
    }

    QStringList labels() const
    {
        QStringList shown;
        for (int surface = 0; surface < view->surfaceCount(); ++surface)
            shown << view->axesScene(surface).channelLabel;
        return shown;
    }

    void play(quint64 sample)
    {
        panel->setPlayhead(sample, true);
        require(waitFor([&] { return !panel->isBuilding(); }), "a playing frame never finished");
    }
};

void test_the_layout_control_offers_three_layouts_and_starts_single()
{
    ThreeChannelFixture fixture;

    QComboBox *layouts = fixture.layoutBox();

    require(layouts && layouts->count() == 3 && layouts->itemText(0) == "Single"
                && layouts->itemText(1) == "Side by side" && layouts->itemText(2) == "Stacked",
            "the Layout control did not offer Single, Side by side and Stacked");
    require(layouts->currentIndex() == 0 && fixture.view->surfaceCount() == 1, "the panel did not start in Single");
}

void test_side_by_side_shows_every_channel_the_spectrogram_shows_in_order()
{
    ThreeChannelFixture fixture;

    fixture.choose(1);

    require(fixture.labels() == QStringList({"A", "B", "C"}), "Side by side did not show A, B and C in order");
    require(fixture.view->layout() == SpectrumLayout::SideBySide, "the view was not laid out side by side");
    require(!fixture.channelBox()->isVisible(), "the channel list stayed visible in Side by side");
}

void test_hiding_a_channel_rebuilds_nothing_for_the_others()
{
    ThreeChannelFixture fixture;
    fixture.choose(1);
    QSignalSpy requests(fixture.panel, &Spectrum3DPanel::gridRequested);

    fixture.panel->setChannelVisible(1, false);
    fixture.waitUntilBuilt();

    require(fixture.labels() == QStringList({"A", "C"}), "hiding B did not leave A and C");
    require(std::abs(fixture.view->placement(1).boxMax.x() - fixture.view->placement(1).boxMin.x() - 0.47f) < 1e-4f,
            "the two remaining surfaces were not half the width less the gap");
    require(requests.count() == 0, "hiding a channel rebuilt the channels still shown");

    fixture.panel->setChannelVisible(1, true);
    fixture.waitUntilBuilt();

    require(fixture.labels() == QStringList({"A", "B", "C"}), "showing B again did not put it back in the middle");
    // B's grid for this window was kept while it was hidden.
    require(requests.count() == 0, "showing B again rebuilt a grid that was kept");
}

void test_stacked_cells_equal_single_builds_per_channel()
{
    std::vector<std::vector<float>> single;
    {
        ThreeChannelFixture singleFixture;
        for (int channel = 0; channel < 3; ++channel) {
            singleFixture.channelBox()->setCurrentIndex(channel);
            singleFixture.waitUntilBuilt();
            single.push_back(singleFixture.view->cells(0));
        }
    }
    require(single[0] != single[1] && single[1] != single[2], "the three channels' grids were not distinct");
    // A fresh panel, so Stacked builds its channels together rather than reusing Single's grids.
    ThreeChannelFixture fixture;

    fixture.choose(2);

    require(fixture.view->surfaceCount() == 3, "Stacked did not show three surfaces");
    for (int surface = 0; surface < 3; ++surface)
        require(fixture.view->cells(surface) == single[static_cast<size_t>(surface)],
                "a stacked surface's cells differed from that channel's Single build");
    require(fixture.view->currentCamera().pitchDegrees == stackedPitchDegrees, "Stacked did not lower the camera");
}

// Silent, but its reads wait until the gate opens.
class GatedSource : public SampleSource<std::complex<float>>
{
public:
    explicit GatedSource(size_t length) : length(length) {}
    std::atomic<bool> open{false};
    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t count) override
    {
        QElapsedTimer waited;
        waited.start();
        while (!open && waited.elapsed() < 10000)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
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

void test_the_badge_waits_for_every_channel()
{
    ThreeChannelFixture fixture;
    auto gated = std::make_shared<GatedSource>(2000000);
    fixture.panel->setChannels({{fixture.sources[0], QStringLiteral("A")},
                                {fixture.sources[1], QStringLiteral("B")},
                                {gated, QStringLiteral("C")}});
    fixture.waitUntilBuilt();
    auto *badge = fixture.panel->findChild<QLabel *>(QStringLiteral("spectrum3dBadge"));
    require(fixture.layoutBox() != nullptr, "the panel has no Layout control");

    fixture.layoutBox()->setCurrentIndex(1);
    settle(800);
    const QString whileWaiting = badge->text();
    gated->open = true;
    fixture.waitUntilBuilt();

    require(whileWaiting != "MAX HOLD", "the badge read MAX HOLD before every channel was built");
    require(badge->text() == "MAX HOLD", "the badge did not reach MAX HOLD once every channel was built");
}

void test_fewer_channels_drop_the_surfaces_of_channels_gone()
{
    ThreeChannelFixture fixture;
    fixture.choose(1);
    fixture.panel->hide();
    QSignalSpy points(fixture.panel, &Spectrum3DPanel::hoverPointChanged);
    auto *readout = fixture.panel->findChild<QLabel *>(QStringLiteral("spectrum3dHover"));

    fixture.panel->setChannels({{fixture.sources[0], QStringLiteral("A")}});
    fixture.panel->setAbsoluteFrequency(true);
    emit fixture.view->hoverChanged(true, 2, 100, 768);

    require(fixture.view->surfaceCount() == 1, "surfaces of channels that are gone stayed in the view");
    require(readout->text() == "—" && points.count() >= 1 && !points.last().at(3).toBool(),
            "a hover on a surface of a channel that is gone was read");
}

void test_the_layout_control_shows_only_with_several_channels()
{
    ThreeChannelFixture fixture;
    require(fixture.layoutBox() && fixture.layoutBox()->isVisible(), "the Layout control was hidden with three channels");

    fixture.panel->setChannels({{fixture.sources[0], QStringLiteral("A")}});

    require(!fixture.layoutBox()->isVisible(), "the Layout control stayed visible with one channel");
}

// Whether anything is painted within a few pixels of a point.
bool paintedNear(const QImage &image, QPointF point)
{
    for (int y = int(point.y()) - 4; y <= int(point.y()) + 4; ++y)
        for (int x = int(point.x()) - 4; x <= int(point.x()) + 4; ++x)
            if (image.rect().contains(x, y) && qAlpha(image.pixel(x, y)) > 0)
                return true;
    return false;
}

void test_the_shared_time_axis_stays_on_the_outer_edge_side_by_side()
{
    // Camera slightly left of centre: in a narrow surface's own space it looks to be on the right.
    SpectrumCamera camera;
    camera.yawDegrees = -10.0f;
    require(camera.eye().x() > 0.1f && camera.eye().x() < 0.4f, "the camera was not slightly left of centre");
    QMatrix4x4 model;
    model.scale(0.293f, 1.0f, 1.0f);
    SpectrumAxesScene scene;
    scene.valid = true;
    scene.axes = {0.0, 1.0, -500.0, 500.0, 10, 10};
    scene.parts.frequency = false;
    scene.parts.power = PowerScale::None;
    Spectrum3DOverlay overlay(nullptr);
    overlay.resize(800, 600);
    const QMatrix4x4 viewProjection = camera.viewProjection(800.0f / 600.0f);
    overlay.setCamera(viewProjection, camera.eye());
    overlay.setScenes({scene}, {model});
    QImage image(800, 600, QImage::Format_ARGB32);
    image.fill(Qt::transparent);

    overlay.render(&image);

    const auto pixelOfPoint = [&](QVector3D point) {
        const QVector4D clip = viewProjection * model * QVector4D(point, 1.0f);
        return QPointF((clip.x() / clip.w() + 1.0) / 2.0 * 800, (1.0 - clip.y() / clip.w()) / 2.0 * 600);
    };
    require(paintedNear(image, pixelOfPoint({0.0f, 0.0f, 0.5f})), "the time axis was not on the left (outer) edge");
    require(!paintedNear(image, pixelOfPoint({1.0f, 0.0f, 0.5f})), "the time axis was drawn on the inner edge");
}

void test_hovering_the_third_surface_names_its_channel()
{
    ThreeChannelFixture fixture;
    fixture.choose(1);
    QSignalSpy points(fixture.panel, &Spectrum3DPanel::hoverPointChanged);
    auto *readout = fixture.panel->findChild<QLabel *>(QStringLiteral("spectrum3dHover"));

    emit fixture.view->hoverChanged(true, 2, 100, 768);

    require(readout->text().startsWith("C: +0.000250 MHz"), "the readout did not name channel C and its cell");
    require(points.count() >= 1 && points.last().at(0).toInt() == 2 && points.last().at(3).toBool(),
            "the 2D crosshair was not sent to channel C");
}

void test_spectrogram_hover_marks_the_matching_surface()
{
    ThreeChannelFixture fixture;
    fixture.choose(1);

    fixture.panel->showSpectrogramHover(2, 50000, 250.0, true);

    require(fixture.view->axesScene(2).hasMarker && !fixture.view->axesScene(0).hasMarker,
            "a hover on channel C in the spectrogram did not mark C's surface alone");
}

void test_playing_scrolls_every_channel()
{
    ThreeChannelFixture fixture;
    std::vector<std::vector<float>> fresh;
    for (int channel = 0; channel < 3; ++channel) {
        fixture.channelBox()->setCurrentIndex(channel);
        fixture.play(403000);
        fresh.push_back(fixture.view->cells(0));
    }
    fixture.play(400000);
    fixture.choose(1);

    fixture.play(403000);

    require(fixture.view->surfaceCount() == 3, "playing side by side did not show three surfaces");
    for (int surface = 0; surface < 3; ++surface)
        require(fixture.view->cells(surface) == fresh[static_cast<size_t>(surface)],
                "a scrolled surface differed from a fresh build of its channel");
}

void test_back_to_single_shows_the_chosen_channel_and_the_starting_view()
{
    ThreeChannelFixture fixture;
    fixture.channelBox()->setCurrentIndex(2);
    fixture.waitUntilBuilt();
    fixture.choose(2);

    fixture.choose(0);

    require(fixture.labels() == QStringList({"C"}), "Single did not show the channel list's selection");
    require(fixture.view->currentCamera().pitchDegrees == SpectrumCamera().pitchDegrees,
            "the camera did not return to the starting view");
    require(fixture.channelBox()->isVisible(), "the channel list did not come back in Single");
}

void test_playing_shows_the_window_ending_at_the_playhead()
{
    PlaybackFixture fixture;

    fixture.play(400000);

    // Sample 400000 is in row 781; rows 586 to 780 have fully played.
    if (!near(fixture.axes().lastSeconds, 399.872, 1e-6) || !near(fixture.axes().firstSeconds, 300.032, 1e-6)) {
        std::cerr << fixture.axes().firstSeconds << " to " << fixture.axes().lastSeconds << std::endl;
        require(false, "the playing window did not end at the last played row");
    }
}

void test_a_tone_enters_at_the_front_and_moves_back()
{
    PlaybackFixture fixture;
    fixture.play(450000);
    require(fixture.readoutAt(449000).endsWith("— dB"), "the surface was loud before the tone");

    fixture.play(520000);
    require(!fixture.readoutAt(515000).endsWith("— dB"), "the tone did not reach the front rows");
    require(fixture.readoutAt(480000).endsWith("— dB"), "rows before the tone turned loud");

    fixture.play(560000);
    require(!fixture.readoutAt(515000).endsWith("— dB"), "the tone's first rows were lost as they moved back");
    require(near(fixture.axes().lastSeconds, 1093 * 0.512, 1e-6), "the window did not slide with the playhead");
}

void test_page_turns_while_playing_keep_the_window_on_the_playhead()
{
    PlaybackFixture fixture;
    fixture.play(400000);
    QSignalSpy requests(fixture.panel, &Spectrum3DPanel::gridRequested);
    fixture.source->samplesRead = 0;

    fixture.panel->setVisibleRange(390000, 490000);
    settle(400);
    fixture.play(401000);

    require(requests.count() == 0, "a page turn while playing built the 2D window");
    // Two new rows of 512 samples, not the window's 100000.
    require(fixture.source->samplesRead < 10000, "a page turn rebuilt the whole playing window");
    require(near(fixture.axes().lastSeconds, 400.896, 1e-6), "a page turn moved the playing window");
}

void test_zooming_while_playing_changes_how_much_time_is_shown()
{
    PlaybackFixture fixture;
    fixture.play(400000);

    fixture.panel->setVisibleRange(300000, 500000);
    settle(200);
    fixture.play(401000);

    // 200000 samples are 390 rows of 512.
    require(near(fixture.axes().lastSeconds - fixture.axes().firstSeconds, 199.68, 1e-6),
            "zooming while playing kept the old window length");
    require(near(fixture.axes().lastSeconds, 400.896, 1e-6), "the zoomed window did not end at the playhead");
}

void test_jumping_back_or_looping_keeps_no_old_rows()
{
    PlaybackFixture fixture;
    fixture.play(700000);
    require(!fixture.readoutAt(650000).endsWith("— dB"), "the tone was not on the surface");

    fixture.play(300000);
    for (quint64 sample = 200500; sample < 300000; sample += 5000)
        require(fixture.readoutAt(sample).endsWith("— dB"), "a row from before the jump stayed on the surface");

    fixture.play(700000);
    fixture.play(1000);
    for (quint64 sample = 500; sample < 100000; sample += 5000)
        require(fixture.readoutAt(sample).endsWith("— dB"), "a row from before the loop stayed on the surface");
    require(near(fixture.axes().firstSeconds, 0.0, 1e-9), "after the loop the window did not start at 0");
}

void test_pausing_keeps_the_range_and_fills_in_to_max_hold()
{
    PlaybackFixture fixture;
    fixture.panel->setFFTSize(128);
    fixture.panel->setVisibleRange(0, 1000000);
    require(waitFor([&] { return !fixture.panel->isBuilding(); }) && settle(300), "no grid was built");
    auto *badge = fixture.panel->findChild<QLabel *>(QStringLiteral("spectrum3dBadge"));
    fixture.play(1500000);
    require(badge->text() == "SAMPLED", "wide rows while playing were not marked SAMPLED");
    const double first = fixture.axes().firstSeconds;
    const double last = fixture.axes().lastSeconds;

    fixture.panel->setPlayhead(1500000, false);
    badgeTextsUntilMaxHold(fixture.panel);

    require(fixture.axes().firstSeconds == first && fixture.axes().lastSeconds == last,
            "pausing moved the surface away from where playback stopped");
}

void test_after_pausing_the_spectrogram_window_comes_back()
{
    PlaybackFixture fixture;
    fixture.play(400000);
    fixture.panel->setPlayhead(400000, false);
    require(waitFor([&] { return !fixture.panel->isBuilding(); }) && settle(300), "the pause never settled");

    fixture.panel->setVisibleRange(10000, 110000);
    require(waitFor([&] { return !fixture.panel->isBuilding(); }) && settle(300), "no grid was built");

    require(near(fixture.axes().firstSeconds, 10.0, 1e-9) && near(fixture.axes().lastSeconds, 110.0, 1e-6),
            "the 2D window did not come back after the pause");
}

void test_a_hidden_panel_follows_from_where_playback_is_when_shown()
{
    PlaybackFixture fixture;
    fixture.panel->hide();

    for (quint64 sample = 400000; sample <= 420000; sample += 10000) {
        fixture.panel->setPlayhead(sample, true);
        require(!fixture.panel->isBuilding(), "a hidden panel built a frame");
    }
    fixture.panel->show();
    require(waitFor([&] { return !fixture.panel->isBuilding(); }) && settle(300), "no frame was built when shown");

    require(near(fixture.axes().lastSeconds, 419.84, 1e-6), "the shown panel did not end at the playhead");
}

void test_the_surface_catches_up_with_a_playhead_that_moves_during_a_frame()
{
    PlaybackFixture fixture;

    // Ticks arrive faster than frames finish.
    for (quint64 sample = 400000; sample <= 420000; sample += 1000)
        fixture.panel->setPlayhead(sample, true);
    require(waitFor([&] { return !fixture.panel->isBuilding(); }), "a playing frame never finished");

    require(near(fixture.axes().lastSeconds, 419.84, 1e-6), "the surface stayed behind the playhead");
}

void test_changing_the_fft_size_while_playing_rebuilds_at_the_playhead()
{
    PlaybackFixture fixture;
    fixture.play(400000);

    fixture.panel->setFFTSize(256);
    require(waitFor([&] { return !fixture.panel->isBuilding(); }), "a playing frame never finished");

    // 100000 samples at FFT 256 play as 512 rows of 195 samples.
    require(fixture.axes().columns == 256, "the playing surface kept the old FFT size");
    require(near(fixture.axes().lastSeconds, 2051 * 0.195, 1e-6), "the new layout did not end at the playhead");
}

void test_pausing_while_hidden_fills_in_where_playback_stopped()
{
    PlaybackFixture fixture;
    fixture.play(400000);
    fixture.panel->hide();
    fixture.panel->setPlayhead(900000, true);

    fixture.panel->setPlayhead(900000, false);
    fixture.panel->show();
    require(waitFor([&] { return !fixture.panel->isBuilding(); }) && settle(300), "no grid was built when shown");

    // Sample 900000 is in row 1757; rows 1562 to 1756 have fully played.
    require(near(fixture.axes().firstSeconds, 799.744, 1e-6) && near(fixture.axes().lastSeconds, 899.584, 1e-6),
            "the panel filled in an old window instead of where playback stopped");
}

void test_pausing_before_the_first_frame_fills_in_where_playback_stopped()
{
    PlaybackFixture fixture;

    fixture.panel->setPlayhead(400000, true);
    fixture.panel->setPlayhead(400000, false);
    require(waitFor([&] { return !fixture.panel->isBuilding(); }) && settle(300), "the pause never settled");

    require(near(fixture.axes().firstSeconds, 300.032, 1e-6) && near(fixture.axes().lastSeconds, 399.872, 1e-6),
            "a quick play and pause did not stop where playback was");
}

void test_pausing_a_max_hold_surface_keeps_it_and_its_readout()
{
    PlaybackFixture fixture;
    fixture.play(560000);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();
    auto *readout = fixture.panel->findChild<QLabel *>(QStringLiteral("spectrum3dHover"));
    emit view->hoverChanged(true, 0, 190, 768);
    const QString before = readout->text();
    QSignalSpy requests(fixture.panel, &Spectrum3DPanel::gridRequested);

    fixture.panel->setPlayhead(560000, false);
    settle(400);

    require(requests.count() == 0, "pausing rebuilt a surface that already held every FFT");
    require(readout->text() == before, "pausing cleared the readout under the pointer");
}

void test_pausing_near_the_start_fills_in_the_rows_not_yet_played()
{
    PlaybackFixture fixture(0);
    fixture.play(30000);
    require(fixture.readoutAt(90000).endsWith("— dB"), "a row not yet played was filled while playing");

    fixture.panel->setPlayhead(30000, false);
    require(waitFor([&] { return !fixture.panel->isBuilding(); }) && settle(300), "the pause never settled");

    require(!fixture.readoutAt(90000).endsWith("— dB"), "pausing near the start left rows empty");
}

void test_a_failing_read_does_not_retry_until_the_next_tick()
{
    PlaybackFixture fixture;
    fixture.source->failing = true;

    fixture.panel->setPlayhead(400000, true);
    const bool idle = waitFor([&] { return !fixture.panel->isBuilding(); }, 1000);
    const int failedBefore = fixture.source->failedReads;
    settle(300);

    require(idle && fixture.source->failedReads == failedBefore, "a failed frame was retried at once, again and again");
}

void test_the_play_button_asks_to_play_and_pause()
{
    PlaybackFixture fixture;
    QSignalSpy requests(fixture.panel, &Spectrum3DPanel::playRequested);
    auto *button = fixture.panel->findChild<QToolButton *>(QStringLiteral("spectrum3dPlay"));
    require(button && button->text() == "Play", "the panel had no Play button");

    button->click();
    fixture.panel->setPlayhead(1000, true);

    require(requests.count() == 1 && requests.last().at(0).toBool(), "Play did not ask to play");
    require(button->isChecked() && button->text() == "Pause", "the button did not turn to Pause while playing");

    button->click();

    require(requests.count() == 2 && !requests.last().at(0).toBool(), "Pause did not ask to pause");
}

void test_the_button_follows_playback_started_elsewhere()
{
    PlaybackFixture fixture;
    QSignalSpy requests(fixture.panel, &Spectrum3DPanel::playRequested);
    auto *button = fixture.panel->findChild<QToolButton *>(QStringLiteral("spectrum3dPlay"));
    require(button != nullptr, "the panel had no Play button");

    fixture.panel->setPlayhead(1000, true);
    const bool playingShown = button->isChecked() && button->text() == "Pause";
    fixture.panel->setPlayhead(2000, false);

    require(playingShown, "playback started elsewhere did not show Pause");
    require(!button->isChecked() && button->text() == "Play", "a pause elsewhere did not show Play");
    require(requests.count() == 0, "following playback asked for playback");
}

void test_play_that_does_not_start_shows_play_again()
{
    PlaybackFixture fixture;
    auto *button = fixture.panel->findChild<QToolButton *>(QStringLiteral("spectrum3dPlay"));
    require(button != nullptr, "the panel had no Play button");

    // Nothing answers, as when there is no recording to play.
    button->click();

    require(!button->isChecked() && button->text() == "Play", "the button showed playback that never started");
}

void test_the_time_label_shows_the_playhead()
{
    PlaybackFixture fixture;
    auto *label = fixture.panel->findChild<QLabel *>(QStringLiteral("spectrum3dTime"));
    require(label != nullptr, "the panel had no playhead time");

    fixture.panel->setPlayhead(250000, false);

    require(label->text() == "t = 250.000000 s", "the time label did not show the playhead");
}

void test_speed_and_loop_choices_are_reported_and_set_quietly()
{
    PlaybackFixture fixture;
    QSignalSpy speeds(fixture.panel, &Spectrum3DPanel::speedChosen);
    QSignalSpy loops(fixture.panel, &Spectrum3DPanel::loopingChosen);
    auto *speed = fixture.panel->findChild<QSlider *>(QStringLiteral("spectrum3dSpeed"));
    auto *label = fixture.panel->findChild<QLabel *>(QStringLiteral("spectrum3dSpeedLabel"));
    auto *loop = fixture.panel->findChild<QCheckBox *>(QStringLiteral("spectrum3dLoop"));
    require(speed && label && loop, "the panel had no speed slider or Loop");
    require(label->text() == "1×" && speed->value() == playbackSpeedPosition(1.0),
            "the speed slider did not start at 1×");

    speed->setValue(playbackSpeedPosition(0.1));
    loop->setChecked(true);

    require(speeds.count() == 1 && speeds.last().at(0).toDouble() == 0.1 && label->text() == "0.1×",
            "choosing a speed was not reported and shown");
    require(loops.count() == 1 && loops.last().at(0).toBool(), "turning Loop on was not reported");

    fixture.panel->setSpeed(0.01);
    fixture.panel->setLooping(false);

    require(label->text() == "0.01×" && speed->value() == playbackSpeedPosition(0.01) && !loop->isChecked(),
            "speed or Loop set from elsewhere was not shown");
    require(speeds.count() == 1 && loops.count() == 1, "a choice made elsewhere was reported back");
}

QScrollBar *timeScrollBar(Spectrum3DPanel *panel)
{
    auto *bar = panel->findChild<QScrollBar *>(QStringLiteral("spectrum3dTimeScroll"));
    require(bar != nullptr, "the panel had no time scrollbar");
    return bar;
}

void test_the_time_scrollbar_shows_the_window_within_the_recording()
{
    Fixture fixture;
    require(waitFor([&] { return !fixture.panel->isBuilding(); }), "no grid was built");
    QScrollBar *bar = timeScrollBar(fixture.panel);
    require(bar->minimum() == 0 && bar->maximum() == 900000 && bar->pageStep() == 100000
                && bar->singleStep() == 10000 && bar->value() == 0,
            "the scrollbar did not span the recording with a window-sized handle at the start");

    fixture.panel->setVisibleRange(300000, 400000);

    require(bar->value() == 300000, "the scrollbar did not follow the spectrogram's window");
}

void test_scrolling_the_scrollbar_centres_the_spectrogram_there()
{
    Fixture fixture;
    QSignalSpy centres(fixture.panel, &Spectrum3DPanel::timeCentreRequested);

    timeScrollBar(fixture.panel)->triggerAction(QAbstractSlider::SliderPageStepAdd);

    require(centres.count() == 1 && centres.last().at(0).toULongLong() == 150000,
            "a page along the scrollbar did not centre the spectrogram on the next window");
}

void test_updates_leave_a_held_scrollbar_handle_alone()
{
    Fixture fixture;
    QScrollBar *bar = timeScrollBar(fixture.panel);
    bar->setSliderDown(true);

    fixture.panel->setVisibleRange(300000, 400000);

    require(bar->value() == 0, "an update moved the handle while it was held");
}

void test_alt_wheel_over_the_surface_steps_a_tenth_of_the_window()
{
    Fixture fixture;
    auto *view = fixture.panel->findChild<Spectrum3DView *>();
    QSignalSpy centres(fixture.panel, &Spectrum3DPanel::timeCentreRequested);
    const QPointF middle(view->width() / 2.0, view->height() / 2.0);
    QWheelEvent plain(middle, view->mapToGlobal(middle), QPoint(), QPoint(0, -120), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(view, &plain);
    require(centres.count() == 0, "a plain wheel scrolled in time instead of zooming");

    QWheelEvent alt(middle, view->mapToGlobal(middle), QPoint(), QPoint(0, -120), Qt::NoButton,
                    Qt::AltModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(view, &alt);

    require(centres.count() == 1 && centres.last().at(0).toULongLong() == 60000,
            "Alt+wheel toward you did not step a tenth of the window later");
}

void test_scrolling_while_playing_moves_the_playhead()
{
    PlaybackFixture fixture;
    fixture.play(400000);
    QSignalSpy centres(fixture.panel, &Spectrum3DPanel::timeCentreRequested);
    QSignalSpy seeks(fixture.panel, &Spectrum3DPanel::playheadRequested);
    QScrollBar *bar = timeScrollBar(fixture.panel);
    require(bar->value() == 300032 && bar->pageStep() == 99840, "the scrollbar did not show the playing window");

    bar->triggerAction(QAbstractSlider::SliderPageStepAdd);

    require(seeks.count() == 1 && seeks.last().at(0).toULongLong() == 499712,
            "scrolling while playing did not move the playhead to the new window's end");
    require(centres.count() == 0, "scrolling while playing moved the spectrogram instead");
}

void test_a_recording_longer_than_the_scrollbar_range_still_scrolls()
{
    Fixture fixture(5000000000ull);
    QScrollBar *bar = timeScrollBar(fixture.panel);
    QSignalSpy centres(fixture.panel, &Spectrum3DPanel::timeCentreRequested);

    fixture.panel->setVisibleRange(4000000000ull, 4000100000ull);
    bar->triggerAction(QAbstractSlider::SliderPageStepAdd);

    require(bar->maximum() > 0 && centres.count() == 1, "the long recording's scrollbar did not scroll");
    const quint64 centre = centres.last().at(0).toULongLong();
    require(centre > 4000100000ull && centre < 4000200000ull,
            "a page along a long recording's scrollbar did not land on the next window");
}

void test_double_clicking_the_floating_title_bar_maximizes_and_restores()
{
    QMainWindow window;
    window.setCentralWidget(new QWidget(&window));
    auto *panel = new Spectrum3DPanel(QStringLiteral("3D Spectrum"), &window);
    window.addDockWidget(Qt::RightDockWidgetArea, panel);
    window.show();
    panel->setFloating(true);
    panel->setGeometry(100, 100, 300, 200);
    QApplication::processEvents();
    const QRect floatingGeometry = panel->geometry();
    const QRect available = panel->screen()->availableGeometry();
    QMouseEvent doubleClick(QEvent::NonClientAreaMouseButtonDblClick, QPointF(20, -10),
                            panel->mapToGlobal(QPoint(20, -10)), Qt::LeftButton, Qt::LeftButton,
                            Qt::NoModifier);

    QApplication::sendEvent(panel, &doubleClick);
    QApplication::processEvents();

    require(panel->isFloating(), "double-clicking the floating panel's title bar docked it");
    require(panel->frameGeometry() == available,
            "double-clicking did not fill the screen with the window and its title bar");

    QApplication::sendEvent(panel, &doubleClick);
    QApplication::processEvents();

    require(panel->isFloating() && panel->geometry() == floatingGeometry,
            "a second double-click did not restore the earlier size");
}

// The worker finishing is not the surface changing: the result still has to reach the main thread.
void test_a_playing_frame_counts_as_building_until_it_is_shown()
{
    PlaybackFixture fixture;
    fixture.play(400000);

    fixture.panel->setFFTSize(256);
    QThread::msleep(2000);

    require(fixture.panel->isBuilding() || fixture.axes().columns == 256,
            "a finished frame that was not shown yet did not count as building");
}

void test_a_grid_counts_as_building_until_it_is_shown()
{
    Fixture fixture;
    require(waitFor([&] { return !fixture.panel->isBuilding(); }), "no grid was built");
    bool requested = false;
    QObject::connect(fixture.panel, &Spectrum3DPanel::gridRequested, [&] { requested = true; });

    fixture.panel->setVisibleRange(300000, 400000);
    require(waitFor([&] { return requested; }), "the new window was never requested");
    QThread::msleep(2000);

    const auto &axes = fixture.panel->findChild<Spectrum3DView *>()->axesScene().axes;
    require(fixture.panel->isBuilding() || near(axes.firstSeconds, 300.0, 1.0),
            "a finished grid that was not shown yet did not count as building");
}

void test_a_still_pointer_reports_what_slides_under_it()
{
    PlaybackFixture fixture;
    fixture.play(400000);
    auto *view = fixture.panel->findChild<Spectrum3DView *>();
    QSignalSpy points(fixture.panel, &Spectrum3DPanel::hoverPointChanged);
    emit view->hoverChanged(true, 0, 100, 768);
    const quint64 before = points.last().at(1).toULongLong();

    fixture.play(410000);

    // Ten seconds on is 19 rows of 512 samples later.
    require(points.last().at(1).toULongLong() == before + 19 * 512,
            "the 2D crosshair did not follow what moved under the pointer");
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
        test_switching_to_stacked_lowers_the_camera_and_back_restores_it();
        test_reset_while_stacked_keeps_the_stacked_view();
        test_a_taller_stack_is_framed_again();
        test_side_by_side_gives_each_surface_its_own_slot();
        test_a_marker_on_one_surface_is_not_drawn_on_another();
        test_hovering_a_side_by_side_surface_names_it();
        test_single_hovers_and_draws_only_the_first_surface();
        test_the_layout_control_offers_three_layouts_and_starts_single();
        test_side_by_side_shows_every_channel_the_spectrogram_shows_in_order();
        test_hiding_a_channel_rebuilds_nothing_for_the_others();
        test_stacked_cells_equal_single_builds_per_channel();
        test_the_badge_waits_for_every_channel();
        test_hovering_the_third_surface_names_its_channel();
        test_fewer_channels_drop_the_surfaces_of_channels_gone();
        test_the_layout_control_shows_only_with_several_channels();
        test_the_shared_time_axis_stays_on_the_outer_edge_side_by_side();
        test_spectrogram_hover_marks_the_matching_surface();
        test_playing_scrolls_every_channel();
        test_back_to_single_shows_the_chosen_channel_and_the_starting_view();
        test_playing_shows_the_window_ending_at_the_playhead();
        test_a_tone_enters_at_the_front_and_moves_back();
        test_page_turns_while_playing_keep_the_window_on_the_playhead();
        test_zooming_while_playing_changes_how_much_time_is_shown();
        test_jumping_back_or_looping_keeps_no_old_rows();
        test_pausing_keeps_the_range_and_fills_in_to_max_hold();
        test_after_pausing_the_spectrogram_window_comes_back();
        test_a_hidden_panel_follows_from_where_playback_is_when_shown();
        test_a_still_pointer_reports_what_slides_under_it();
        test_a_playing_frame_counts_as_building_until_it_is_shown();
        test_a_grid_counts_as_building_until_it_is_shown();
        test_double_clicking_the_floating_title_bar_maximizes_and_restores();
        test_the_time_scrollbar_shows_the_window_within_the_recording();
        test_scrolling_the_scrollbar_centres_the_spectrogram_there();
        test_updates_leave_a_held_scrollbar_handle_alone();
        test_alt_wheel_over_the_surface_steps_a_tenth_of_the_window();
        test_scrolling_while_playing_moves_the_playhead();
        test_a_recording_longer_than_the_scrollbar_range_still_scrolls();
        test_the_play_button_asks_to_play_and_pause();
        test_the_button_follows_playback_started_elsewhere();
        test_play_that_does_not_start_shows_play_again();
        test_the_time_label_shows_the_playhead();
        test_speed_and_loop_choices_are_reported_and_set_quietly();
        test_pausing_while_hidden_fills_in_where_playback_stopped();
        test_pausing_before_the_first_frame_fills_in_where_playback_stopped();
        test_pausing_a_max_hold_surface_keeps_it_and_its_readout();
        test_pausing_near_the_start_fills_in_the_rows_not_yet_played();
        test_a_failing_read_does_not_retry_until_the_next_tick();
        test_the_surface_catches_up_with_a_playhead_that_moves_during_a_frame();
        test_changing_the_fft_size_while_playing_rebuilds_at_the_playhead();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
