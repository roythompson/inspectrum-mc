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
#include <QSet>
#include <QTimer>
#include <atomic>
#include <complex>
#include <memory>
#include <vector>

#include "samplesource.h"
#include "spectrum3daxes.h"
#include "spectrumannotations.h"
#include "spectrumgrid.h"
#include "spectrumlayout.h"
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
    void sampleRateChanged();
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
    // The spectrogram's channel checkboxes: All multi-channel layouts show the channels ticked there.
    void setChannelVisible(int channel, bool visible);
    // As the 2D spectrogram's: the annotations checkbox, the timeline's filter (indices per channel),
    // and a change to the annotations themselves.
    void setAnnotationsEnabled(bool enabled);
    void setAnnotationCommentsEnabled(bool enabled);
    void setAnnotationVisibilityFilter(bool enabled, const std::vector<QSet<int>> &visibleIndices);
    void refreshAnnotations();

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
    // A surface on screen: the channel it shows, its grid and where that grid sits.
    struct ShownSurface
    {
        int channel = -1;
        SpectrumGrid grid;
        SpectrumGridAxes axes;
    };

    QComboBox *layoutComboBox;
    QComboBox *channelComboBox;
    QComboBox *annotationsComboBox;
    QComboBox *annotationColorsComboBox;
    // Over every channel's whole annotation list, so a transmitter keeps its colour as the window moves.
    QHash<QString, QColor> transmitterPalette;
    QAction *playAction;
    QSlider *speedSlider;
    QLabel *speedLabel;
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
    QFutureWatcher<std::vector<SpectrumGrid>> watcher;
    // While playing: the waterfall's layout, the rows on screen, and the frame being built.
    bool following = false;
    // As playback last reported, which the Play button shows.
    bool playbackRunning = false;
    quint64 playhead = 0;
    WaterfallLayout waterfall;
    WaterfallRows waterfallRows;
    bool waterfallRowsShown = false;
    WaterfallStep frameStep;
    std::vector<int> frameChannels;
    quint64 frameGeneration = 0;
    QFutureWatcher<std::vector<SpectrumGrid>> frameWatcher;
    // Set when a build starts, cleared when its result arrives: a watcher's future finishes
    // before its finished signal reaches the main thread.
    bool gridInFlight = false;
    bool frameInFlight = false;
    std::shared_ptr<std::atomic<quint64>> generation;
    std::vector<Spectrum3DChannel> channels;
    // As the spectrogram's channel checkboxes last reported.
    std::vector<bool> channelVisible;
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
    std::vector<ShownSurface> surfaces;
    bool annotationCommentsEnabled = true;
    bool annotationsEnabled = true;
    bool annotationFilterEnabled = false;
    std::vector<QSet<int>> visibleAnnotationIndices;
    // Each surface's annotation boxes, as the view draws them.
    std::vector<std::vector<AnnotationBox>> surfaceBoxes;
    // Each channel's last paused build of builtFirst..builtLast at builtFftSize, and its rows done.
    std::vector<SpectrumGrid> builtGrids;
    std::vector<int> builtRowsDone;
    quint64 builtFirst = 0;
    quint64 builtLast = 0;
    int builtFftSize = 0;
    // The channels the running paused build is for, in the order of its results.
    std::vector<int> requestedChannels;
    // The window the running paused build is for; its results are kept only while it is still builtFirst..builtLast.
    quint64 requestedFirst = 0;
    quint64 requestedLast = 0;
    int requestedFftSize = 0;
    // The cell the readout describes, or -1.
    int readoutSurface = -1;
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
    SpectrumLayout currentLayout() const;
    void updateChannelBox();
    // Single: the channel list's choice. Otherwise every channel the spectrogram shows, in order.
    std::vector<int> wantedChannels() const;
    std::vector<ShownSurface> builtSurfaces() const;
    bool requestIsCurrent() const;
    void showOnSurfaces(std::vector<ShownSurface> next, bool keepHover);
    void updateBadge();
    void setReadout(bool valid, int surface, int row, int column);
    void updateColormap();
    void updateAxes();
    void updateAnnotations();
    void updateTransmitterPalette();
    // The annotation box under a cell, or -1.
    int boxAt(int surface, int row, int column) const;
    void showHover(bool valid, int surface, int row, int column);
    QString cellReadout(int surface, int row, int column) const;
};
