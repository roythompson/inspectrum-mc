/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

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
#include <QPushButton>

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

void test_max_hold_keeps_the_peak_since_reset()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);
    panel.setFFTSize(64);
    panel.setChannels({channel(std::make_shared<ToneSource>(4000, 250.0, -250.0, 2000), "A")},
                      1000.0);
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

    panel.findChild<QPushButton *>("resetMaxHoldButton")->click();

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

void test_space_plays_and_pauses()
{
    PeriodogramPanel panel(QStringLiteral("Periodogram"), nullptr);

    require(panel.playAction()->shortcut() == QKeySequence(Qt::Key_Space),
            "Space was not the play/pause shortcut");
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
        test_max_hold_keeps_the_peak_since_reset();
        test_absolute_frequency_uses_the_centre_or_its_override();
        test_real_signals_show_only_positive_frequencies();
        test_new_recordings_stop_playback_at_the_start();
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
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
