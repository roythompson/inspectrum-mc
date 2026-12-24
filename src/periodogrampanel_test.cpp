/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "collectionchannelcolor.h"
#include "periodogrampanel.h"
#include "playbackclock.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QSlider>
#include <QImage>
#include <QLabel>
#include <QMainWindow>
#include <QMouseEvent>
#include <QScreen>
#include <QAbstractButton>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <utility>
#include <atomic>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

// Samples before switchSample hold a tone at firstHz, the rest one at secondHz.
class ToneSource : public SampleSource<std::complex<float>>
{
public:
    ToneSource(size_t length, double firstHz, double secondHz, size_t switchSample,
               double centerHz = 0.0, bool real = false, double highestCenterHz = 0.0)
        : centerHz(centerHz), highestCenterHz(std::max(centerHz, highestCenterHz)), real(real)
    {
        for (size_t index = 0; index < length; ++index) {
            const double hz = index < switchSample ? firstHz : secondHz;
            const double phase = 2.0 * M_PI * hz * index / 1000.0;
            samples.emplace_back(std::cos(phase), std::sin(phase));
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
    double rate() override { return 1000.0; }
    float relativeBandwidth() override { return 1.0f; }
    bool realSignal() override { return real; }
    bool hasFrequencyInformation() const override { return centerHz != 0.0; }
    double centerFrequencyAt(size_t) override { return centerHz; }
    bool centerFrequencyRange(double &minimumHz, double &maximumHz) const override
    {
        minimumHz = centerHz;
        maximumHz = highestCenterHz;
        return centerHz != 0.0;
    }

private:
    std::vector<std::complex<float>> samples;
    double centerHz;
    double highestCenterHz;
    bool real;
};

double peakHz(const PeriodogramTrace &trace, const std::vector<float> &power)
{
    const auto peak = std::max_element(power.begin(), power.end()) - power.begin();
    return trace.firstBinHz + static_cast<double>(peak) * trace.binHz;
}

double peakHz(const PeriodogramTrace &trace)
{
    return peakHz(trace, trace.power);
}

PeriodogramChannel channel(std::shared_ptr<ToneSource> source, const char *label)
{
    return {std::move(source), QString::fromLatin1(label)};
}

void test_each_channel_shows_its_own_spectrum()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setFFTSize(64);

    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A"),
                       channel(std::make_shared<ToneSource>(4000, -125.0, -125.0, 4000), "B")},
                      1000.0);

    const auto &traces = panel.traces();
    require(traces.size() == 2, "each channel did not get a trace");
    require(traces[0].label == "A" && std::abs(peakHz(traces[0]) - 250.0) < 1.0,
            "channel A's trace did not peak at its +250 Hz tone");
    require(traces[1].label == "B" && std::abs(peakHz(traces[1]) - -125.0) < 1.0,
            "channel B's trace did not peak at its -125 Hz tone");
    require(traces[0].color != traces[1].color, "channel traces shared one colour");
}

void test_hidden_channels_have_no_trace()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A"),
                       channel(std::make_shared<ToneSource>(4000, -125.0, -125.0, 4000), "B")},
                      1000.0);

    panel.setChannelVisible(0, false);

    require(panel.traces().size() == 1 && panel.traces()[0].label == "B",
            "a hidden channel still had a trace");
}

void test_real_time_playback_moves_one_second_of_samples_per_second()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A")},
                      1000.0);
    quint64 reported = 0;
    QObject::connect(&panel, &PeriodogramPanel::playheadMoved,
                     [&reported](quint64 sample, bool) { reported = sample; });

    panel.playAction()->trigger();
    panel.advanceBy(0.5);

    require(panel.position() == 500 && reported == 500,
            "1x playback did not move half a second of samples in half a second");
    auto timeLabel = panel.findChild<QLabel *>("playheadTimeLabel");
    require(timeLabel != nullptr && timeLabel->text().contains("0.500000"),
            "the playhead time was not shown");
}

void test_pausing_reports_the_playhead_as_stopped()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A")},
                      1000.0);
    panel.playAction()->trigger();
    panel.advanceBy(0.5);
    quint64 reported = 0;
    bool reportedPlaying = true;
    QObject::connect(&panel, &PeriodogramPanel::playheadMoved,
                     [&](quint64 sample, bool playing) {
                         reported = sample;
                         reportedPlaying = playing;
                     });

    panel.playAction()->trigger();

    require(!reportedPlaying && reported == 500,
            "pausing did not report the playhead as stopped where it paused");
}

void test_a_click_on_the_spectrogram_pauses_playback_there()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A")},
                      1000.0);
    panel.playAction()->trigger();
    panel.advanceBy(0.5);
    quint64 reported = 0;
    bool reportedPlaying = true;
    QObject::connect(&panel, &PeriodogramPanel::playheadMoved,
                     [&](quint64 sample, bool playing) {
                         reported = sample;
                         reportedPlaying = playing;
                     });

    panel.pauseAt(2000);
    panel.advanceBy(0.5);

    require(!reportedPlaying && reported == 2000, "a click did not stop playback at the clicked sample");
    require(!panel.playAction()->isChecked(),
            "the Play button still showed playback running");
}

void test_speed_slows_playback()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A")},
                      1000.0);
    auto speed = panel.findChild<QSlider *>("playbackSpeedSlider");
    auto label = panel.findChild<QLabel *>("playbackSpeedLabel");
    require(speed != nullptr && label != nullptr && label->text() == "1×"
                && speed->value() == playbackSpeedPosition(1.0),
            "playback speed did not default to real time on a slider");

    speed->setValue(playbackSpeedPosition(0.01));
    panel.playAction()->trigger();
    panel.advanceBy(1.0);

    require(panel.position() == 10, "0.01x playback did not move 10 samples in a second");
}

void test_speed_set_from_elsewhere_drives_playback()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A")},
                      1000.0);

    panel.setSpeed(0.1);
    panel.playAction()->trigger();
    panel.advanceBy(1.0);

    require(panel.findChild<QLabel *>("playbackSpeedLabel")->text() == "0.1×"
                && panel.findChild<QSlider *>("playbackSpeedSlider")->value() == playbackSpeedPosition(0.1),
            "a speed set from elsewhere was not shown");
    require(panel.position() == 100, "0.1x set from elsewhere did not move 100 samples in a second");
}

void test_a_dragged_speed_between_the_old_steps_drives_playback()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A")},
                      1000.0);

    panel.findChild<QSlider *>("playbackSpeedSlider")->setValue(713);
    panel.playAction()->trigger();
    panel.advanceBy(1.0);

    require(panel.findChild<QLabel *>("playbackSpeedLabel")->text() == "0.37×",
            "the label did not show the dragged speed");
    require(panel.position() == 370, "0.37x did not move 370 samples in a second");
}

void test_choosing_a_speed_or_loop_is_reported()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    double reportedSpeed = 0.0;
    bool reportedLooping = false;
    QObject::connect(&panel, &PeriodogramPanel::speedChanged, [&](double speed) { reportedSpeed = speed; });
    QObject::connect(&panel, &PeriodogramPanel::loopingChanged, [&](bool looping) { reportedLooping = looping; });
    auto speed = panel.findChild<QSlider *>("playbackSpeedSlider");

    speed->setValue(playbackSpeedPosition(0.01));
    panel.findChild<QCheckBox *>("loopCheckBox")->setChecked(true);

    require(reportedSpeed == 0.01, "choosing a speed was not reported");
    require(reportedLooping, "turning Loop on was not reported");
}

void test_looping_set_from_elsewhere_wraps_playback()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setChannels({channel(std::make_shared<ToneSource>(1000, 250.0, 250.0, 1000), "A")},
                      1000.0);

    panel.setLooping(true);
    panel.playAction()->trigger();
    panel.advanceBy(1.25);

    require(panel.findChild<QCheckBox *>("loopCheckBox")->isChecked(), "looping set from elsewhere was not shown");
    require(panel.playAction()->isChecked() && panel.position() == 250,
            "looping set from elsewhere did not wrap to the start");
}

void test_playback_stops_at_the_end_unless_looping()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setChannels({channel(std::make_shared<ToneSource>(1000, 250.0, 250.0, 1000), "A")},
                      1000.0);
    panel.playAction()->trigger();

    panel.advanceBy(2.0);

    require(!panel.playAction()->isChecked() && panel.position() == 999,
            "playback did not stop on the last sample");

    panel.findChild<QCheckBox *>("loopCheckBox")->setChecked(true);
    panel.playAction()->trigger();
    panel.advanceBy(1.25);

    require(panel.playAction()->isChecked() && panel.position() == 250,
            "looping playback did not wrap to the start");
}

void test_time_label_shows_the_hovered_sample_while_paused()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, -250.0, 2000), "A")},
                      1000.0);
    auto timeLabel = panel.findChild<QLabel *>("playheadTimeLabel");

    panel.setHoverPosition(3000, 3.0, 0.0, QString(), true);

    require(timeLabel != nullptr && timeLabel->text().contains("3.000000"),
            "the time label did not follow the hovered sample");
}

void test_time_label_returns_to_the_playhead_when_hover_leaves()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, -250.0, 2000), "A")},
                      1000.0);
    auto timeLabel = panel.findChild<QLabel *>("playheadTimeLabel");
    panel.seek(500);
    panel.setHoverPosition(3000, 3.0, 0.0, QString(), true);

    panel.setHoverPosition(0, 0.0, 0.0, QString(), false);

    require(timeLabel != nullptr && timeLabel->text().contains("0.500000"),
            "the time label did not return to the playhead");
}

void test_time_label_ignores_hover_during_playback()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, -250.0, 2000), "A")},
                      1000.0);
    auto timeLabel = panel.findChild<QLabel *>("playheadTimeLabel");
    panel.playAction()->trigger();
    panel.advanceBy(0.5);

    panel.setHoverPosition(3000, 3.0, 0.0, QString(), true);

    require(timeLabel != nullptr && timeLabel->text().contains("0.500000"),
            "hovering during playback moved the time label off the playhead");
}

void test_hover_scrubs_only_while_paused()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, -250.0, 2000), "A")},
                      1000.0);

    panel.setHoverPosition(3000, 3.0, 0.0, QString(), true);
    require(std::abs(peakHz(panel.traces()[0]) - -250.0) < 1.0,
            "hovering while paused did not show the hovered sample");

    panel.setHoverPosition(0, 0.0, 0.0, QString(), false);
    require(std::abs(peakHz(panel.traces()[0]) - 250.0) < 1.0,
            "leaving the spectrogram did not return to the playhead");

    panel.playAction()->trigger();
    panel.setHoverPosition(3000, 3.0, 0.0, QString(), true);
    panel.advanceBy(0.01);
    require(std::abs(peakHz(panel.traces()[0]) - 250.0) < 1.0,
            "hovering during playback moved the periodogram off the playhead");
}

void test_in_lines_max_hold_keeps_the_peak_since_reset()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, -250.0, 2000), "A")},
                      1000.0);
    panel.findChild<QComboBox *>("periodogramDisplayComboBox")->setCurrentText("Lines");
    panel.findChild<QCheckBox *>("maxHoldCheckBox")->setChecked(true);

    panel.playAction()->trigger();
    panel.advanceBy(1.0);
    panel.advanceBy(2.0);

    const auto &trace = panel.traces()[0];
    const auto binAt = [&trace](double hz) {
        return static_cast<std::size_t>(std::lround((hz - trace.firstBinHz) / trace.binHz));
    };
    require(trace.maxHold[binAt(250.0)] > -10.0f && trace.maxHold[binAt(-250.0)] > -10.0f,
            "max hold did not keep the tones from before and after the switch");

    panel.findChild<QAbstractButton *>("resetMaxHoldButton")->click();

    require(panel.traces()[0].maxHold == panel.traces()[0].power,
            "resetting max hold did not restart it from the current spectrum");
}

void test_absolute_frequency_uses_the_centre_or_its_override()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setFFTSize(64);
    panel.setChannels(
        {channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000, 100.0e6), "A")},
        1000.0);
    require(std::abs(peakHz(panel.traces()[0]) - 250.0) < 1.0,
            "the default view was not relative to the centre");

    panel.setAbsoluteFrequency(true);
    require(std::abs(peakHz(panel.traces()[0]) - 100.00025e6) < 1.0,
            "the absolute view was not offset by the recording's centre");

    panel.setFrequencyOverride(200.0e6, true);
    require(std::abs(peakHz(panel.traces()[0]) - 200.00025e6) < 1.0,
            "the absolute view ignored the frequency override");
}

void test_real_signals_show_only_positive_frequencies()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setFFTSize(64);

    panel.setChannels(
        {channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000, 0.0, true), "A")},
        1000.0);

    const auto &trace = panel.traces()[0];
    require(trace.power.size() == 32 && trace.firstBinHz == 0.0,
            "a real signal's trace did not start at DC and cover half the bins");
}

void test_new_recordings_stop_playback_at_the_start()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A")},
                      1000.0);
    panel.playAction()->trigger();
    panel.advanceBy(1.0);

    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "B")},
                      1000.0);

    require(!panel.playAction()->isChecked() && panel.position() == 0,
            "opening another recording did not stop playback at the start");
}

void test_hover_reading_snaps_to_the_nearest_bin()
{
    const std::vector<PeriodogramTrace> traces{
        {0, "A", QColor("#40c4ff"), 100.0, 10.0, {-50.0f, -40.0f, -30.0f}, {}},
    };

    const auto readings = periodogramReadingsAt(traces, 113.0);

    require(readings.size() == 1 && readings[0].trace == 0
                && readings[0].frequencyHz == 110.0 && readings[0].power == -40.0f,
            "the hover reading was not the nearest bin's frequency and power");
}

void test_hover_reading_skips_traces_that_do_not_cover_the_frequency()
{
    const std::vector<PeriodogramTrace> traces{
        {0, "A", QColor("#ff5252"), 100.0, 10.0, {-50.0f, -40.0f, -30.0f}, {}},
        {1, "B", QColor("#40c4ff"), 200.0, 10.0, {-20.0f, -10.0f, -5.0f}, {}},
    };

    const auto readings = periodogramReadingsAt(traces, 212.0);

    require(readings.size() == 1 && readings[0].trace == 1
                && readings[0].frequencyHz == 210.0 && readings[0].power == -10.0f,
            "a trace that does not reach the hovered frequency was read");
}

void test_separate_bands_get_separate_segments()
{
    const std::vector<PeriodogramTrace> traces{
        {0, "A", QColor("#ff5252"), 100.0, 10.0, {-50.0f, -40.0f, -30.0f}, {}},
        {1, "B", QColor("#40c4ff"), 200.0, 10.0, {-20.0f, -10.0f, -5.0f}, {}},
    };

    const auto segments = periodogramSegments(traces);

    require(segments.size() == 2
                && segments[0].lowHz == 100.0 && segments[0].highHz == 120.0
                && segments[1].lowHz == 200.0 && segments[1].highHz == 220.0,
            "two separate bands did not get one segment each");
}

void test_overlapping_bands_share_one_segment()
{
    const std::vector<PeriodogramTrace> traces{
        {0, "A", QColor("#ff5252"), 115.0, 10.0, {-50.0f, -40.0f, -30.0f}, {}},
        {1, "B", QColor("#40c4ff"), 100.0, 10.0, {-20.0f, -10.0f, -5.0f}, {}},
    };

    const auto segments = periodogramSegments(traces);

    require(segments.size() == 1 && segments[0].lowHz == 100.0 && segments[0].highHz == 135.0,
            "overlapping bands were not merged into one segment");
}

void test_axis_skips_the_frequencies_between_segments()
{
    const PeriodogramAxis axis({{100.0, 120.0}, {200.0, 220.0}}, 0.0, 210.0, 10.0);
    double hz = 0.0;

    require(axis.xFor(100.0) == 0.0 && axis.xFor(120.0) == 100.0
                && axis.xFor(200.0) == 110.0 && axis.xFor(220.0) == 210.0,
            "the segments were not placed side by side with a break between them");
    require(std::isnan(axis.xFor(160.0)), "a skipped frequency was given a position");
    require(!axis.frequencyAt(105.0, hz), "the break between segments read as a frequency");
    require(axis.frequencyAt(160.0, hz) && hz == 210.0,
            "a position in the second segment read the wrong frequency");
}

void test_fixed_rf_span_covers_every_channels_tuning_range()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setFFTSize(64);
    panel.setChannels(
        {channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000, 100.0e6, false, 101.0e6),
                 "A"),
         channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000, 120.0e6), "B")},
        1000.0);
    panel.setAbsoluteFrequency(true);
    require(panel.axisSegments().size() == 2,
            "without Fixed RF span the gap between the channels was not skipped");

    panel.setFixedFrequencyView(true);

    const auto &segments = panel.axisSegments();
    require(segments.size() == 1 && segments[0].lowHz == 100.0e6 - 500.0
                && segments[0].highHz == 120.0e6 + 500.0,
            "Fixed RF span did not cover every channel's full tuning range");
}

int tracePixels(QWidget *plot)
{
    const QImage image = plot->grab().toImage();
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor color = image.pixelColor(x, y);
            count += color.blue() > 180 && color.red() < 120 ? 1 : 0;
        }
    }
    return count;
}

void test_hovering_the_plot_keeps_the_traces()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A")},
                      1000.0);
    panel.resize(600, 400);
    panel.show();
    QApplication::processEvents();
    auto plot = panel.findChild<QWidget *>("periodogramPlot");
    require(plot != nullptr && tracePixels(plot) > 0, "the trace was not drawn before hovering");

    const QPointF centre(plot->width() / 2.0, plot->height() / 2.0);
    QMouseEvent move(QEvent::MouseMove, centre, plot->mapToGlobal(centre.toPoint()),
                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(plot, &move);

    require(tracePixels(plot) > 0, "hovering the plot erased the trace");
}

void doubleClickTitleBar(QWidget *window)
{
    QMouseEvent doubleClick(QEvent::NonClientAreaMouseButtonDblClick, QPointF(20, -10),
                            window->mapToGlobal(QPoint(20, -10)), Qt::LeftButton,
                            Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(window, &doubleClick);
    QApplication::processEvents();
}

void test_double_clicking_a_floating_panel_maximizes_and_restores_it()
{
    QMainWindow window;
    window.setCentralWidget(new QWidget(&window));
    auto panel = new PeriodogramPanel(QStringLiteral("Periodogram"), &window);
    window.addDockWidget(Qt::RightDockWidgetArea, panel);
    window.show();
    panel->setFloating(true);
    panel->setGeometry(100, 100, 300, 200);
    QApplication::processEvents();
    const QRect floatingGeometry = panel->geometry();
    const QRect available = panel->screen()->availableGeometry();

    doubleClickTitleBar(panel);

    require(panel->isFloating(), "double-clicking the floating panel docked it");
    require(panel->frameGeometry() == available,
            "double-clicking did not fill the screen with the window and its title bar");

    doubleClickTitleBar(panel);

    require(panel->isFloating() && panel->geometry() == floatingGeometry,
            "a second double-click did not restore the earlier size");
}

void test_a_floating_panel_first_opens_over_the_middle_of_the_main_window()
{
    QMainWindow window;
    window.setCentralWidget(new QWidget(&window));
    auto panel = new PeriodogramPanel(QStringLiteral("Periodogram"), &window);
    window.addDockWidget(Qt::RightDockWidgetArea, panel);
    panel->setFloating(true);
    panel->hide();
    window.setGeometry(40, 30, 700, 500);
    window.show();
    QApplication::processEvents();

    panel->show();
    QApplication::processEvents();

    const QPoint offset = panel->frameGeometry().center() - window.frameGeometry().center();
    require(panel->isFloating() && offset.manhattanLength() <= 2,
            "the floating panel did not open over the middle of the main window");
    require(panel->width() < window.width() && panel->height() < window.height(),
            "the floating panel opened larger than the main window");
}

void test_the_controls_take_two_rows()
{
    QMainWindow window;
    window.setCentralWidget(new QWidget(&window));
    auto panel = new PeriodogramPanel(QStringLiteral("Periodogram"), &window);
    window.addDockWidget(Qt::RightDockWidgetArea, panel);
    window.resize(700, 500);
    window.show();
    QApplication::processEvents();

    // Controls of different heights are centred on a row to within a pixel.
    const auto geometryOf = [panel](const char *name) {
        return panel->findChild<QWidget *>(QString::fromLatin1(name))->geometry();
    };
    const auto onRow = [&geometryOf](const char *name, int y) {
        return geometryOf(name).top() <= y && y <= geometryOf(name).bottom();
    };
    const int transport = geometryOf("playButton").center().y();
    const int settings = geometryOf("averageSpinBox").center().y();
    require(onRow("periodogramDisplayComboBox", settings)
                && onRow("densityPersistenceSlider", settings)
                && onRow("maxHoldCheckBox", settings),
            "the display and averaging controls were not on one row");
    require(onRow("playbackSpeedSlider", transport) && !onRow("averageSpinBox", transport)
                && transport < settings,
            "the transport controls were not on a row above them");
}

void test_space_plays_and_pauses()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);

    require(panel.playAction()->shortcut() == QKeySequence(Qt::Key_Space),
            "Space was not the play/pause shortcut");
}

std::vector<float> densityCells(const PeriodogramDensity &density)
{
    std::vector<float> cells;
    for (int row = 0; row < PeriodogramDensity::rows(); ++row)
        for (int column = 0; column < density.columns(); ++column)
            cells.push_back(density.hits(column, row));
    return cells;
}

void choose(PeriodogramPanel &panel, const char *display)
{
    auto box = panel.findChild<QComboBox *>("periodogramDisplayComboBox");
    require(box != nullptr, "there was no Display control");
    box->setCurrentText(QString::fromLatin1(display));
}

void test_the_display_offers_lines_and_density_and_starts_on_density()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);

    auto box = panel.findChild<QComboBox *>("periodogramDisplayComboBox");

    require(box != nullptr, "there was no Display control");
    require(box->count() == 2 && box->itemText(0) == "Lines" && box->itemText(1) == "Density",
            "the Display control did not offer Lines and Density");
    require(box->currentText() == "Density", "the Periodogram did not start on Density");
}

void test_max_hold_is_on_in_density_and_off_in_lines()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    auto maxHold = panel.findChild<QCheckBox *>("maxHoldCheckBox");

    const bool atStart = maxHold->isChecked();
    choose(panel, "Lines");
    const bool inLines = maxHold->isChecked();
    choose(panel, "Density");
    const bool backInDensity = maxHold->isChecked();

    require(atStart, "Max hold was off in Density at the start");
    require(!inLines, "choosing Lines left Max hold on");
    require(backInDensity, "choosing Density again left Max hold off");
}

void test_max_hold_survives_missing_samples_and_recovers()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    auto *slider = panel.findChild<QSlider *>("densityPersistenceSlider");
    for (int persistence : {0, 5, slider->maximum()}) {
        slider->setValue(persistence);
        panel.setChannels({channel(std::make_shared<ToneSource>(1024, 125, 125, 1024), "short"),
                           channel(std::make_shared<ToneSource>(4096, 125, 125, 4096), "long")}, 1024);
        panel.playAction()->trigger();
        const float peak = panel.traces()[0].maxHold[40];
        panel.advanceBy(1.5);
        const auto &gap = panel.traces()[0];
        require(!std::isfinite(gap.power[40]) && !std::isnan(gap.maxHold[40]), "invalid hold during gap");
        if (persistence == slider->maximum())
            require(gap.maxHold[40] == peak, "Hold lost a peak during a gap");
        if (persistence == 0)
            require(gap.maxHold == gap.power, "zero persistence retained an old peak");
        panel.seek(0);
        panel.advanceBy(0.25);
        const auto &live = panel.traces()[0];
        require(std::isfinite(live.maxHold[40]) && live.maxHold[40] >= live.power[40],
                "max hold did not recover when the signal returned");
    }
}

void test_loop_density_counts_both_sides_and_whole_loops()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(1024, 125, 125, 1024), "A"),
                       channel(std::make_shared<ToneSource>(550, 125, 125, 550), "B")}, 1024);
    panel.findChild<QSlider *>("densityPersistenceSlider")->setValue(0);
    panel.setLooping(true);
    panel.seek(896);
    panel.playAction()->trigger();
    panel.advanceBy(0.25);
    require(panel.density(0).total() == 4 && panel.density(1).total() == 2,
            "a wrapped frame lost the tail or head of a channel");
    panel.advanceBy(2.0);
    require(panel.density(0).total() == 32 && panel.density(1).total() == 16,
            "whole loops or partial final FFTs were counted incorrectly");
    panel.advanceBy(600.0);
    require(panel.density(0).total() == 8192, "loops did not share a single frame budget");
}

void test_hidden_panel_skips_density_and_keeps_playback()
{
    struct CountingSource : ToneSource {
        CountingSource() : ToneSource(40000, 250, -250, 20000) {}
        std::atomic<size_t> samples{0};
        std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t length) override
        {
            samples += length;
            return ToneSource::getSamples(start, length);
        }
    };
    auto source = std::make_shared<CountingSource>();
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setFFTSize(64);
    panel.setChannels({channel(source, "A")}, 1000);
    source->samples = 0;
    panel.setHoverPosition(30000, 30, 0, QString(), true);
    require(source->samples < 256 * 64 && panel.density(0).empty(), "hidden hover built a density");
    panel.show();
    require(panel.density(0).total() == 256, "showing the panel did not rebuild density");
    panel.hide();
    panel.playAction()->trigger();
    source->samples = 0;
    panel.advanceBy(1.0);
    require(panel.position() == 1000 && source->samples < 16 * 64,
            "hidden playback stopped or read density FFTs");
    panel.show();
    panel.advanceBy(0.5);
    require(panel.density(0).total() == 8, "reopening playback retained stale density");
}

void test_lines_computes_no_density()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A")},
                      1000.0);

    choose(panel, "Lines");
    panel.playAction()->trigger();
    panel.advanceBy(0.5);
    const bool emptyWhilePlaying = panel.density(0).empty();
    panel.playAction()->trigger();

    require(emptyWhilePlaying, "Lines counted FFTs into a density while playing");
    require(panel.density(0).empty(), "Lines built a density on pausing");
}

void test_playing_adds_every_fft_the_playhead_passed_to_the_faded_density()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A")},
                      1000.0);
    panel.playAction()->trigger();
    const double before = panel.density(0).total();

    panel.advanceBy(0.5);

    // 500 samples pass; FFTs of 64 start at 0, 64, ... 448: eight of them.
    const double expected = before * std::exp2(-1.0) + 8.0;
    require(std::abs(panel.density(0).total() - expected) < 1e-3,
            "half a second did not fade the density by the default half-life of 0.5 s and add 8 FFTs");
}

void test_persistence_sets_the_half_life()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A")},
                      1000.0);
    auto persistence = panel.findChild<QSlider *>("densityPersistenceSlider");
    require(persistence != nullptr, "there was no Persistence control");
    require(persistence->minimum() == 0 && persistence->maximum() == 21
                && persistence->value() == 5,
            "Persistence did not run 0 to 2 s, then Hold, from 0.5 s");
    persistence->setValue(20);
    panel.playAction()->trigger();
    const double before = panel.density(0).total();

    panel.advanceBy(0.5);

    const double expected = before * std::exp2(-0.25) + 8.0;
    require(std::abs(panel.density(0).total() - expected) < 1e-3,
            "a Persistence of 2 s did not fade half a second by a quarter of a half-life");
}

void test_at_zero_persistence_only_this_frame_is_shown()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(8000, 250.0, -250.0, 2000), "A")},
                      1000.0);
    panel.findChild<QSlider *>("densityPersistenceSlider")->setValue(0);
    panel.playAction()->trigger();
    panel.advanceBy(1.0);
    panel.advanceBy(1.5);

    panel.advanceBy(0.5);

    // From sample 2,500 to 3,000 FFTs start at 2,560 ... 2,944: seven, and nothing older.
    require(std::abs(panel.density(0).total() - 7.0) < 1e-9,
            "at zero Persistence the density kept FFTs from earlier frames");
    require(panel.traces()[0].maxHold == panel.traces()[0].power,
            "at zero Persistence max hold did not follow the live spectrum");
    require(panel.findChild<QLabel *>("densityPersistenceLabel")->text() == "0.0 s",
            "zero Persistence was not labelled 0.0 s");
}

void test_turning_persistence_to_zero_before_a_frame_of_no_time_keeps_max_hold_a_number()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(8000, 250.0, -250.0, 2000), "A")},
                      1000.0);
    panel.playAction()->trigger();
    panel.advanceBy(1.0);
    panel.advanceBy(1.5);
    panel.findChild<QSlider *>("densityPersistenceSlider")->setValue(0);

    panel.advanceBy(0.0);

    bool numbers = true;
    for (const float held : panel.traces()[0].maxHold)
        numbers = numbers && std::isfinite(held);
    require(numbers, "max hold became NaN on a frame of no time at zero Persistence");
}

void test_in_density_max_hold_falls_toward_the_live_spectrum()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(8000, 250.0, -250.0, 2000), "A")},
                      1000.0);
    panel.findChild<QCheckBox *>("maxHoldCheckBox")->setChecked(true);
    panel.playAction()->trigger();
    panel.advanceBy(1.0);
    panel.advanceBy(1.5);
    const PeriodogramTrace before = panel.traces()[0];
    const auto bin = static_cast<std::size_t>(
        std::lround((250.0 - before.firstBinHz) / before.binHz));
    const float gapBefore = before.maxHold[bin] - before.power[bin];

    panel.advanceBy(0.5);

    const auto &after = panel.traces()[0];
    const float halfway = after.power[bin] + (before.maxHold[bin] - after.power[bin]) / 2.0f;
    require(gapBefore > 20.0f, "max hold did not keep the tone from before the switch");
    require(std::abs(after.maxHold[bin] - halfway) < 0.01f,
            "half a second did not halve max hold's height above the live spectrum at the 0.5 s default");
    bool above = true;
    for (std::size_t index = 0; index < after.power.size(); ++index)
        above = above && after.maxHold[index] >= after.power[index];
    require(above, "max hold fell below the live spectrum");
}

void test_at_full_persistence_max_hold_and_the_density_hold()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(8000, 250.0, -250.0, 2000), "A")},
                      1000.0);
    panel.findChild<QCheckBox *>("maxHoldCheckBox")->setChecked(true);
    auto persistence = panel.findChild<QSlider *>("densityPersistenceSlider");
    persistence->setValue(persistence->maximum());
    panel.playAction()->trigger();
    panel.advanceBy(1.0);
    panel.advanceBy(1.5);
    const PeriodogramTrace before = panel.traces()[0];
    const double totalBefore = panel.density(0).total();

    panel.advanceBy(1.0);

    const auto &after = panel.traces()[0];
    require(after.maxHold == before.maxHold, "at full Persistence max hold fell");
    // 1000 samples from 2500 pass FFT starts 2560, 2624, ... 3456: fifteen of them.
    require(std::abs(panel.density(0).total() - (totalBefore + 15.0)) < 1e-3,
            "at full Persistence the density faded");
    require(panel.findChild<QLabel *>("densityPersistenceLabel")->text() == "Hold",
            "full Persistence was not labelled Hold");
}

void test_above_the_budget_playback_counts_a_spread_and_says_so()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(700000, 250.0, 250.0, 700000), "A")},
                      1000.0);
    panel.setSpeed(4.0);
    auto note = panel.findChild<QLabel *>("densitySamplingLabel");
    require(note != nullptr, "there was no sampling note");
    panel.playAction()->trigger();

    panel.advanceBy(150.0);
    const double total = panel.density(0).total();
    const bool shownAbove = !note->isHidden();
    const QString text = note->text();
    panel.advanceBy(0.1);

    // 600,000 samples pass: 9,375 FFTs of 64, so 8,192 of them, 1 in 2.
    require(std::abs(total - 8192.0) < 1.0, "a frame above the budget did not add exactly the budget");
    require(shownAbove && text == "1 in 2 FFTs", "the note did not say 1 in 2 FFTs");
    require(note->isHidden(), "the note stayed up for a frame within the budget");
}

void test_paused_density_is_rebuilt_from_256_ffts_around_the_shown_sample()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(40000, 250.0, -250.0, 20000), "A")},
                      1000.0);

    panel.setHoverPosition(10000, 0.0, 0.0, QString(), true);
    const std::vector<float> first = densityCells(panel.density(0));
    const double firstTotal = panel.density(0).total();
    panel.setHoverPosition(30000, 0.0, 0.0, QString(), true);
    const std::vector<float> other = densityCells(panel.density(0));
    panel.setHoverPosition(10000, 0.0, 0.0, QString(), true);

    require(firstTotal == 256.0 && panel.density(0).total() == 256.0,
            "a paused density did not hold 256 FFTs");
    require(densityCells(panel.density(0)) == first, "the same point did not give the same density");
    require(other != first, "a different point gave the same density");
}

void test_pausing_rebuilds_the_density_around_the_playhead()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(40000, 250.0, -250.0, 20000), "A")},
                      1000.0);
    panel.playAction()->trigger();
    panel.advanceBy(10.0);

    panel.playAction()->trigger();
    const std::vector<float> paused = densityCells(panel.density(0));
    panel.setHoverPosition(30000, 0.0, 0.0, QString(), true);
    panel.setHoverPosition(0, 0.0, 0.0, QString(), false);

    require(panel.density(0).total() == 256.0, "pausing did not rebuild from 256 FFTs");
    require(densityCells(panel.density(0)) == paused,
            "the paused density was not the one around the playhead");
}

void test_each_visible_channel_has_its_own_density_and_a_hidden_one_has_none()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(40000, 250.0, 250.0, 40000), "A"),
                       channel(std::make_shared<ToneSource>(40000, -125.0, -125.0, 40000, 0.0, true),
                               "B")},
                      1000.0);

    panel.setChannelVisible(0, false);
    panel.setChannelVisible(0, true);
    const bool bothBuilt = !panel.density(0).empty() && !panel.density(1).empty();
    const int columnsA = panel.density(0).columns();
    const int columnsB = panel.density(1).columns();
    panel.setChannelVisible(1, false);

    require(bothBuilt, "each visible channel did not get a density");
    require(columnsA == 64 && columnsB == 32,
            "a density did not have one column per bin of its trace");
    require(panel.density(1).empty(), "a hidden channel kept its density");
    require(!panel.density(0).empty(), "hiding one channel emptied another's density");
}

void test_changing_a_setting_while_playing_empties_the_densities()
{
    const std::vector<std::pair<const char *, std::function<void(PeriodogramPanel &)>>> changes{
        {"FFT size", [](PeriodogramPanel &panel) { panel.setFFTSize(128); }},
        {"power min", [](PeriodogramPanel &panel) { panel.setPowerMin(-90); }},
        {"power max", [](PeriodogramPanel &panel) { panel.setPowerMax(-10); }},
        {"sample rate", [](PeriodogramPanel &panel) { panel.setSampleRate(2000.0); }},
        {"frequency mode", [](PeriodogramPanel &panel) { panel.setAbsoluteFrequency(true); }},
        {"frequency override",
         [](PeriodogramPanel &panel) { panel.setFrequencyOverride(1.0e6, true); }},
    };
    for (const auto &change : changes) {
        PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
        panel.show();
        panel.setFFTSize(64);
        panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A"),
                           channel(std::make_shared<ToneSource>(4000, -125.0, -125.0, 4000), "B")},
                          1000.0);
        panel.playAction()->trigger();
        panel.advanceBy(0.5);
        require(!panel.density(0).empty() && !panel.density(1).empty(),
                "playing did not fill the densities");

        change.second(panel);

        if (!panel.density(0).empty() || !panel.density(1).empty())
            throw std::runtime_error(std::string("changing the ") + change.first
                                     + " kept the old density");
    }
}

// Pixels right of centre in the middle half of the plot's height, in the hue of colour (any hue
// if invalid), away from the grey labels and grid and the legend at the top.
int pixelsInHue(QWidget *plot, const QColor &colour)
{
    const QImage image = plot->grab().toImage();
    int count = 0;
    for (int y = image.height() / 4; y < image.height() * 3 / 4; ++y) {
        for (int x = image.width() / 2; x < image.width(); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            if (pixel.hsvSaturationF() > 0.3 && pixel.valueF() > 0.15
                && (!colour.isValid() || std::abs(pixel.hsvHue() - colour.hsvHue()) < 12))
                ++count;
        }
    }
    return count;
}

// Plays a channel whose 250 Hz tone gives way to -250 Hz, so only the density remembers 250 Hz loud;
// the power range puts the tones' -6 dB halfway up the plot.
void playPastTheSwitch(PeriodogramPanel &panel, std::vector<PeriodogramChannel> channels)
{
    panel.setFFTSize(64);
    panel.setPowerMin(-40);
    panel.setPowerMax(30);
    panel.setChannels(channels, 1000.0);
    panel.resize(700, 450);
    panel.show();
    panel.playAction()->trigger();
    for (int frame = 0; frame < 40; ++frame)
        panel.advanceBy(0.1);
    QApplication::processEvents();
}

void test_at_hold_the_most_seen_cells_are_drawn_bright()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    auto persistence = panel.findChild<QSlider *>("densityPersistenceSlider");
    persistence->setValue(persistence->maximum());

    playPastTheSwitch(panel, {channel(std::make_shared<ToneSource>(6000, 250.0, -250.0, 2000), "A")});

    // The map's bright end runs red to yellow; the trace is blue.
    const QImage image = panel.findChild<QWidget *>("periodogramPlot")->grab().toImage();
    int bright = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            if (pixel.hsvSaturationF() > 0.5 && pixel.valueF() > 0.7 && pixel.hsvHue() < 80)
                ++bright;
        }
    }
    require(bright > 0, "at Hold no cell was drawn near the colour map's bright end");
}

void test_density_is_drawn_where_the_lines_no_longer_are()
{
    PeriodogramPanel density(QStringLiteral("Periodogram"), nullptr);
    PeriodogramPanel lines(QStringLiteral("Periodogram"), nullptr);
    choose(lines, "Lines");

    playPastTheSwitch(density, {channel(std::make_shared<ToneSource>(6000, 250.0, -250.0, 2000), "A")});
    playPastTheSwitch(lines, {channel(std::make_shared<ToneSource>(6000, 250.0, -250.0, 2000), "A")});

    const int lit = pixelsInHue(density.findChild<QWidget *>("periodogramPlot"), QColor());
    require(lit > 0, "the density of the earlier 250 Hz tone was not drawn");
    require(pixelsInHue(lines.findChild<QWidget *>("periodogramPlot"), QColor()) == 0,
            "Lines drew something where only a density belongs");
}

void test_one_channel_uses_the_spectrogram_colours_and_several_their_tints()
{
    PeriodogramPanel single(QStringLiteral("Periodogram"), nullptr);
    PeriodogramPanel several(QStringLiteral("Periodogram"), nullptr);
    const QColor cyan(collectionChannelColorName(1));

    playPastTheSwitch(single, {channel(std::make_shared<ToneSource>(6000, 250.0, -250.0, 2000), "A")});
    playPastTheSwitch(several,
                      {channel(std::make_shared<ToneSource>(6000, -125.0, -125.0, 6000), "A"),
                       channel(std::make_shared<ToneSource>(6000, 250.0, -250.0, 2000), "B")});

    // A lone channel's trace is cyan; tinted, its density would show no other hue.
    const QImage image = single.findChild<QWidget *>("periodogramPlot")->grab().toImage();
    int otherHues = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            if (pixel.hsvSaturationF() > 0.5 && pixel.valueF() > 0.3 && pixel.hsvHue() < 150)
                ++otherHues;
        }
    }
    require(otherHues > 0, "a lone channel's density was tinted rather than in the spectrogram's colours");
    require(pixelsInHue(several.findChild<QWidget *>("periodogramPlot"), cyan) > 0,
            "the second channel's density was not drawn in its cyan tint");
}

// The row a density puts a power in, for the default -100 to 0 dB.
int densityRow(double powerDb)
{
    return static_cast<int>((powerDb + 100.0) / 100.0 * PeriodogramDensity::rows());
}

void test_a_real_signals_density_shows_its_positive_frequencies_paused_and_playing()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(40000, 125.0, 125.0, 40000, 0.0, true),
                               "A")},
                      1000.0);
    const auto &trace = panel.traces()[0];
    const int toneColumn = static_cast<int>(std::lround((125.0 - trace.firstBinHz) / trace.binHz));
    const auto loudHits = [&]() {
        float hits = 0.0f;
        for (int row = densityRow(-20.0); row < PeriodogramDensity::rows(); ++row)
            hits += panel.density(0).hits(toneColumn, row);
        return hits;
    };

    const float paused = loudHits();
    panel.playAction()->trigger();
    panel.advanceBy(20.0);
    const float playing = loudHits();

    require(paused == 256.0f, "the paused density did not hear the +125 Hz tone in its column");
    require(playing > 0.9f * panel.density(0).total(),
            "the playing density did not hear the +125 Hz tone in its column");
}

void test_fading_follows_wall_time_not_recording_time()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, 250.0, 4000), "A")},
                      1000.0);
    panel.setSpeed(0.5);
    panel.playAction()->trigger();
    const double before = panel.density(0).total();

    panel.advanceBy(0.5);

    // Half a wall second at 0.5× passes 250 samples: FFTs start at 0, 64, 128 and 192.
    const double expected = before * std::exp2(-1.0) + 4.0;
    require(std::abs(panel.density(0).total() - expected) < 1e-3,
            "at 0.5× half a second did not fade by a 0.5 s half-life of wall time");
}

void test_the_paused_density_is_centred_on_the_shown_sample()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(40000, 250.0, -250.0, 10000), "A")},
                      1000.0);
    const double firstBinHz = panel.traces()[0].firstBinHz;
    const double binHz = panel.traces()[0].binHz;
    const auto loudHitsAt = [&](double hz) {
        const int column = static_cast<int>(std::lround((hz - firstBinHz) / binHz));
        float hits = 0.0f;
        for (int row = densityRow(-20.0); row < PeriodogramDensity::rows(); ++row)
            hits += panel.density(0).hits(column, row);
        return hits;
    };

    panel.setHoverPosition(10100, 0.0, 0.0, QString(), true);

    // 256 FFTs of 64 around sample 10,100 hear the 250 Hz tone before 10,000 and -250 Hz after it, about half each.
    require(loudHitsAt(250.0) > 100.0f && loudHitsAt(-250.0) > 100.0f,
            "the paused density was not centred on the hovered sample");
}

// A tone whose recording retunes from one centre frequency to another at switchSample.
class RetuningSource : public ToneSource
{
public:
    RetuningSource(size_t length, size_t switchSample, double firstCenterHz, double secondCenterHz)
        : ToneSource(length, 250.0, 250.0, length, firstCenterHz, false, secondCenterHz),
          switchSample(switchSample), firstCenterHz(firstCenterHz), secondCenterHz(secondCenterHz)
    {
    }
    double centerFrequencyAt(size_t sample) override
    {
        return sample < switchSample ? firstCenterHz : secondCenterHz;
    }

private:
    size_t switchSample;
    double firstCenterHz;
    double secondCenterHz;
};

void test_a_retune_in_absolute_frequency_starts_the_density_afresh()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.show();
    panel.setFFTSize(64);
    panel.setAbsoluteFrequency(true);
    panel.setChannels({channel(std::make_shared<RetuningSource>(4000, 2000, 1.0e6, 2.0e6), "A")},
                      1000.0);
    panel.playAction()->trigger();
    panel.advanceBy(1.9);

    panel.advanceBy(0.5);

    // From sample 1,900 to 2,400 FFTs start at 1,920 ... 2,368: eight, and nothing from before the retune.
    require(panel.density(0).total() == 8.0,
            "hits from before the retune were kept and drawn in the new band");
}

// The brightest pixel left of centre in the middle half of the plot's height, in the hue of colour.
int brightestLeftInHue(QWidget *plot, const QColor &colour)
{
    const QImage image = plot->grab().toImage();
    int brightest = 0;
    for (int y = image.height() / 4; y < image.height() * 3 / 4; ++y) {
        for (int x = 0; x < image.width() / 2; ++x) {
            const QColor pixel = image.pixelColor(x, y);
            if (pixel.hsvSaturationF() > 0.3 && std::abs(pixel.hsvHue() - colour.hsvHue()) < 12)
                brightest = std::max(brightest, pixel.value());
        }
    }
    return brightest;
}

void test_a_channel_that_has_ended_fades_while_the_others_play()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    const QColor cyan(collectionChannelColorName(1));
    panel.setFFTSize(64);
    panel.setPowerMin(-40);
    panel.setPowerMax(30);
    panel.setChannels({channel(std::make_shared<ToneSource>(20000, 250.0, 250.0, 20000), "A"),
                       channel(std::make_shared<ToneSource>(4000, -250.0, -250.0, 4000), "B")},
                      1000.0);
    panel.resize(700, 450);
    panel.show();
    panel.playAction()->trigger();
    for (int frame = 0; frame < 45; ++frame)
        panel.advanceBy(0.1);
    QApplication::processEvents();
    const int justEnded = brightestLeftInHue(panel.findChild<QWidget *>("periodogramPlot"), cyan);

    for (int frame = 0; frame < 30; ++frame)
        panel.advanceBy(0.1);
    QApplication::processEvents();
    const int later = brightestLeftInHue(panel.findChild<QWidget *>("periodogramPlot"), cyan);

    require(justEnded > 0, "the ended channel's density was not drawn");
    require(later < justEnded, "three half-lives after its end the ended channel's density was as bright");
}

}

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    try {
        test_each_channel_shows_its_own_spectrum();
        test_a_click_on_the_spectrogram_pauses_playback_there();
        test_hidden_channels_have_no_trace();
        test_real_time_playback_moves_one_second_of_samples_per_second();
        test_pausing_reports_the_playhead_as_stopped();
        test_speed_slows_playback();
        test_playback_stops_at_the_end_unless_looping();
        test_speed_set_from_elsewhere_drives_playback();
        test_a_dragged_speed_between_the_old_steps_drives_playback();
        test_choosing_a_speed_or_loop_is_reported();
        test_looping_set_from_elsewhere_wraps_playback();
        test_time_label_shows_the_hovered_sample_while_paused();
        test_time_label_returns_to_the_playhead_when_hover_leaves();
        test_time_label_ignores_hover_during_playback();
        test_hover_scrubs_only_while_paused();
        test_in_lines_max_hold_keeps_the_peak_since_reset();
        test_absolute_frequency_uses_the_centre_or_its_override();
        test_real_signals_show_only_positive_frequencies();
        test_new_recordings_stop_playback_at_the_start();
        test_the_controls_take_two_rows();
        test_space_plays_and_pauses();
        test_hover_reading_snaps_to_the_nearest_bin();
        test_hover_reading_skips_traces_that_do_not_cover_the_frequency();
        test_hovering_the_plot_keeps_the_traces();
        test_separate_bands_get_separate_segments();
        test_overlapping_bands_share_one_segment();
        test_axis_skips_the_frequencies_between_segments();
        test_fixed_rf_span_covers_every_channels_tuning_range();
        test_double_clicking_a_floating_panel_maximizes_and_restores_it();
        test_a_floating_panel_first_opens_over_the_middle_of_the_main_window();
        test_the_display_offers_lines_and_density_and_starts_on_density();
        test_max_hold_is_on_in_density_and_off_in_lines();
        test_max_hold_survives_missing_samples_and_recovers();
        test_loop_density_counts_both_sides_and_whole_loops();
        test_hidden_panel_skips_density_and_keeps_playback();
        test_lines_computes_no_density();
        test_playing_adds_every_fft_the_playhead_passed_to_the_faded_density();
        test_persistence_sets_the_half_life();
        test_at_zero_persistence_only_this_frame_is_shown();
        test_turning_persistence_to_zero_before_a_frame_of_no_time_keeps_max_hold_a_number();
        test_in_density_max_hold_falls_toward_the_live_spectrum();
        test_at_full_persistence_max_hold_and_the_density_hold();
        test_above_the_budget_playback_counts_a_spread_and_says_so();
        test_paused_density_is_rebuilt_from_256_ffts_around_the_shown_sample();
        test_pausing_rebuilds_the_density_around_the_playhead();
        test_each_visible_channel_has_its_own_density_and_a_hidden_one_has_none();
        test_a_real_signals_density_shows_its_positive_frequencies_paused_and_playing();
        test_fading_follows_wall_time_not_recording_time();
        test_the_paused_density_is_centred_on_the_shown_sample();
        test_a_retune_in_absolute_frequency_starts_the_density_afresh();
        test_a_channel_that_has_ended_fades_while_the_others_play();
        test_changing_a_setting_while_playing_empties_the_densities();
        test_density_is_drawn_where_the_lines_no_longer_are();
        test_at_hold_the_most_seen_cells_are_drawn_bright();
        test_one_channel_uses_the_spectrogram_colours_and_several_their_tints();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
