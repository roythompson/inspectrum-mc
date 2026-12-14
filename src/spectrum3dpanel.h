/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QColor>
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

class QComboBox;
class QLabel;
class QSlider;
class Spectrum3DView;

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

signals:
    void gridRequested(int channel, quint64 firstSample, quint64 lastSample, int fftSize);
    // The hovered point, for a crosshair in the spectrogram; valid is false when the hover ends.
    void hoverPointChanged(int channel, quint64 sample, double frequencyOffsetHz, bool valid);

protected:
    void showEvent(QShowEvent *event) override;

private:
    QComboBox *channelComboBox;
    QSlider *heightSlider;
    QLabel *badge;
    QLabel *hoverLabel;
    Spectrum3DView *view;
    QTimer rebuildTimer;
    QFutureWatcher<SpectrumGrid> watcher;
    std::shared_ptr<std::atomic<quint64>> generation;
    std::vector<Spectrum3DChannel> channels;
    QList<QColor> tints;
    quint64 firstSample = 0;
    quint64 lastSample = 0;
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

    void scheduleRebuild();
    void rebuild();
    void showGrid();
    void updateColormap();
    void updateAxes();
    void showHover(bool valid, int row, int column);
};
