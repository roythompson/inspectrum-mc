/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QColor>
#include <QRect>
#include <QDockWidget>
#include <QFutureWatcher>
#include <QList>
#include <QTimer>
#include <atomic>
#include <complex>
#include <memory>
#include <vector>

#include "samplesource.h"
#include "spectrum3daxes.h"
#include "spectrumgrid.h"
#include "spectrumwaterfall.h"

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QScrollBar;
class QSlider;
class Spectrum3DView;
struct Spectrum3DProgress;

struct Spectrum3DChannel
{
    std::shared_ptr<SampleSource<std::complex<float>>> source;
    QString label;
};

// Shows the time window on screen in the spectrogram as a 3D surface.
class Spectrum3DPanel : public QDockWidget
{
    Q_OBJECT

public:
    Spectrum3DPanel(const QString &title, QWidget *parent);
    ~Spectrum3DPanel() override;
    void setChannels(const std::vector<Spectrum3DChannel> &channels);
    bool isBuilding() const;

public slots:
    void setVisibleRange(quint64 firstSample, quint64 lastSample);
    void setFFTSize(int size);
    void setPowerMin(int power);
    void setPowerMax(int power);
    void setChannelTints(const QList<QColor> &tints);
    void setAbsoluteFrequency(bool absolute);
    void setFrequencyOverride(double frequencyHz, bool enabled);
    // While playing, the surface shows the window ending at the playhead and slides with it.
    void setPlayhead(quint64 sample, bool playing);
    // Select a speed or looping, as the other playback controls chose.
    void setSpeed(double speed);
    void setLooping(bool looping);
    // Marks the spectrogram's hovered point on the surface when it lies on the grid shown.
    void showSpectrogramHover(int channel, quint64 sample, double frequencyOffsetHz, bool valid);

signals:
    // The panel's own playback controls; the playback itself runs elsewhere.
    void playRequested(bool playing);
    void speedChosen(double speed);
    void loopingChosen(bool looping);
    // The time scrollbar: centre the spectrogram here, or, while playing, move the playhead here.
    void timeCentreRequested(quint64 sample);
    void playheadRequested(quint64 sample);
    void gridRequested(int channel, quint64 firstSample, quint64 lastSample, int fftSize);
    // The hovered point, for a crosshair in the spectrogram; valid is false when the hover ends.
    void hoverPointChanged(int channel, quint64 sample, double frequencyOffsetHz, bool valid);

protected:
    bool event(QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    QComboBox *channelComboBox;
    QAction *playAction;
    QComboBox *speedComboBox;
    QCheckBox *loopCheckBox;
    QLabel *timeLabel;
    QScrollBar *timeScrollBar;
    // The floating size to go back to after a title-bar double-click maximized it.
    QRect geometryBeforeMaximize;
    // Samples per scrollbar step, so a long recording fits the scrollbar's int range.
    quint64 scrollUnit = 1;
    QSlider *heightSlider;
    QLabel *badge;
    QLabel *hoverLabel;
    Spectrum3DView *view;
    QTimer rebuildTimer;
    // Polls the running build for its preview and finished rows, at most one surface update per tick.
    QTimer progressTimer;
    std::shared_ptr<Spectrum3DProgress> progress;
    bool previewShown = false;
    QFutureWatcher<SpectrumGrid> watcher;
    // While playing: the waterfall's layout, the rows on screen, and the frame being built.
    bool following = false;
    // As playback last reported, which the Play button shows.
    bool playbackRunning = false;
    quint64 playhead = 0;
    WaterfallLayout waterfall;
    WaterfallRows waterfallRows;
    bool waterfallRowsShown = false;
    WaterfallStep frameStep;
    int frameChannel = -1;
    quint64 frameGeneration = 0;
    QFutureWatcher<SpectrumGrid> frameWatcher;
    std::shared_ptr<std::atomic<quint64>> generation;
    std::vector<Spectrum3DChannel> channels;
    QList<QColor> tints;
    // The range built: the spectrogram's window, or where playback paused.
    quint64 firstSample = 0;
    quint64 lastSample = 0;
    // The spectrogram's visible window as last reported.
    quint64 reportedFirst = 0;
    quint64 reportedLast = 0;
    int fftSize = 1024;
    int powerMin = -100;
    int powerMax = 0;
    bool absoluteFrequency = false;
    bool frequencyOverrideEnabled = false;
    double frequencyOverrideHz = 0.0;
    // The grid on screen, the channel it came from, and where it sits.
    SpectrumGrid shownGrid;
    int shownChannel = -1;
    int requestedChannel = -1;
    SpectrumGridAxes shownAxes;
    // The cell the readout describes, or -1.
    int readoutRow = -1;
    int readoutColumn = -1;
    // The spectrogram's hovered point, mapped again onto each new grid.
    bool spectrogramHoverValid = false;
    int spectrogramHoverChannel = -1;
    quint64 spectrogramHoverSample = 0;
    double spectrogramHoverOffsetHz = 0.0;

    void scheduleRebuild();
    void rebuild();
    void showGrid();
    void showProgress();
    void toggleFloatingMaximized();
    void showPlayback(quint64 sample, bool playing);
    void followPlayback(bool playing);
    // The range the surface shows, or is about to: the playing window, else the range built.
    void rangeOnSurface(quint64 &first, quint64 &length) const;
    void updateTimeScrollBar();
    void scrollTimeTo(int value);
    void requestFrame();
    void showFrame();
    void showOnSurface(const SpectrumGrid &grid, int channel, bool keepHover);
    void setBadge(const SpectrumGrid &grid, int rowsDone);
    void setReadout(bool valid, int row, int column);
    void updateColormap();
    void updateAxes();
    void showHover(bool valid, int row, int column);
    QString cellReadout(int row, int column) const;
};
