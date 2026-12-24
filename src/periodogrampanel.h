/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include "periodogram.h"
#include "periodogramdensity.h"
#include "playbackclock.h"

#include <QColor>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QRect>
#include <QString>
#include <QTimer>

#include <complex>
#include <memory>
#include <vector>

class QAction;
class QCheckBox;
class QComboBox;
class QSlider;
class QLabel;
class QSpinBox;
class PeriodogramPlot;

struct PeriodogramChannel
{
    std::shared_ptr<SampleSource<std::complex<float>>> source;
    QString label;
};

struct PeriodogramTrace
{
    int channel;
    QString label;
    QColor color;
    double firstBinHz;
    double binHz;
    std::vector<float> power;
    // Empty unless max hold is on.
    std::vector<float> maxHold;
};

struct PeriodogramReading
{
    std::size_t trace;
    double frequencyHz;
    float power;
};

// Each trace's bin nearest frequencyHz; traces that don't reach it are left out.
std::vector<PeriodogramReading> periodogramReadingsAt(
    const std::vector<PeriodogramTrace> &traces, double frequencyHz);

struct PeriodogramAxisSegment
{
    double lowHz;
    double highHz;
};

// The bands the traces cover, low to high, merged where they overlap or touch.
std::vector<PeriodogramAxisSegment> periodogramSegments(
    const std::vector<PeriodogramTrace> &traces);

// A frequency axis drawn as segments side by side, with a small break in place
// of the frequencies between them.
class PeriodogramAxis
{
public:
    PeriodogramAxis(std::vector<PeriodogramAxisSegment> segments, double left,
                    double width, double gap);
    const std::vector<PeriodogramAxisSegment> &segments() const { return parts; }
    // NaN for a frequency outside every segment.
    double xFor(double hz) const;
    bool frequencyAt(double x, double &hz) const;
    double segmentLeft(std::size_t segment) const;
    double segmentRight(std::size_t segment) const;

private:
    std::vector<PeriodogramAxisSegment> parts;
    double left;
    double gap;
    double pixelsPerHz = 0.0;
};

// Plays the recording back in time and plots the power spectrum at the
// playhead, one trace per visible channel.
class PeriodogramPanel : public QDockWidget
{
    Q_OBJECT

public:
    PeriodogramPanel(const QString &title, QWidget *parent);
    void setChannels(const std::vector<PeriodogramChannel> &channels, double sampleRate);
    QAction *playAction() const { return play; }
    quint64 position() const { return clock.position(); }
    const std::vector<PeriodogramTrace> &traces() const { return currentTraces; }
    const std::vector<PeriodogramAxisSegment> &axisSegments() const { return currentSegments; }
    // Empty for a hidden channel, and in Lines.
    const PeriodogramDensity &density(int channel) const;

public slots:
    void setSampleRate(double rate);
    // Select a speed or looping, as the other playback controls chose.
    void setSpeed(double speed);
    void setLooping(bool looping);
    void setFFTSize(int size);
    void setPowerMin(int power);
    void setPowerMax(int power);
    void setAbsoluteFrequency(bool absolute);
    void setFrequencyOverride(double frequencyHz, bool enabled);
    // Applies only while frequencies are absolute, as in the spectrogram.
    void setFixedFrequencyView(bool fixed);
    void setChannelVisible(int channel, bool visible);
    void seek(quint64 sample);
    // A click on the spectrogram: stop playing and put the playhead there.
    void pauseAt(quint64 sample);
    void setHoverPosition(quint64 sample, double timeSeconds, double frequencyHz,
                          QString utcTime, bool valid);
    // Moves the playhead by this much wall time; the frame timer calls it.
    void advanceBy(double wallSeconds);

signals:
    void playheadMoved(quint64 sample, bool playing);
    void speedChanged(double speed);
    void loopingChanged(bool looping);

protected:
    bool event(QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    QAction *play;
    QSlider *speedSlider;
    QLabel *speedLabel;
    QCheckBox *loopCheckBox;
    QSpinBox *averageSpinBox;
    QCheckBox *maxHoldCheckBox;
    QLabel *timeLabel;
    QComboBox *displayComboBox;
    QSlider *persistenceSlider;
    QLabel *persistenceLabel;
    QLabel *samplingLabel;
    PeriodogramPlot *plot;
    QTimer frameTimer;
    QElapsedTimer frameClock;

    PlaybackClock clock;
    std::unique_ptr<PeriodogramCalculator> calculator;
    std::vector<PeriodogramChannel> channels;
    std::vector<bool> channelVisible;
    std::vector<PeriodogramTrace> currentTraces;
    // One per channel, whether shown or not.
    std::vector<PeriodogramDensity> densities;
    // The hits a density holds when playing steadily at the current speed; brightness is relative
    // to it, so a channel that stops getting FFTs fades. 0 while paused.
    std::vector<double> densityReferences;
    // Where each density's first column was, to start afresh when a recording retunes.
    std::vector<double> densityFirstBinHz;
    std::vector<PeriodogramAxisSegment> currentSegments;
    bool fixedFrequencyView = false;
    double sampleRate = 0.0;
    int fftSize = 512;
    bool absoluteFrequency = false;
    bool frequencyOverrideEnabled = false;
    double frequencyOverrideHz = 0.0;
    bool hoverValid = false;
    quint64 hoverSample = 0;
    QRect geometryBeforeMaximize;
    bool placedAsWindow = false;

    void toggleFloatingMaximized();
    void setPlaying(bool playing);
    void frameTick();
    quint64 displayedSample() const;
    // wallSeconds of playback since the last frame, for max hold to fall in Density.
    void updateTraces(bool accumulateMaxHold, double wallSeconds = 0.0);
    // Infinite at the slider's Hold end.
    double persistenceHalfLife() const;
    void updateSegments();
    bool densityShown() const;
    void clearDensities();
    void updateDensities();
    void rebuildDensities();
    void addPlayedFFTs(quint64 fromSample, quint64 toSample, quint64 wraps, double wallSeconds);
    void resetMaxHold();
    void updateTimeLabel();
};
