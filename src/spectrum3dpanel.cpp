/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrum3dpanel.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>
#include <QtConcurrent>

#include "spectrogramcolormap.h"
#include "spectrum3dview.h"

namespace {

// Long enough to treat a drag or wheel burst in the spectrogram as one change.
constexpr int rebuildDelayMs = 150;

}

Spectrum3DPanel::Spectrum3DPanel(const QString &title, QWidget *parent)
    : QDockWidget(title, parent), generation(std::make_shared<std::atomic<quint64>>(0))
{
    channelComboBox = new QComboBox;
    channelComboBox->setObjectName(QStringLiteral("spectrum3dChannel"));
    channelComboBox->setToolTip(tr("Channel shown in 3D"));

    heightSlider = new QSlider(Qt::Horizontal);
    heightSlider->setRange(0, 100);
    heightSlider->setValue(30);
    heightSlider->setMaximumWidth(140);
    heightSlider->setToolTip(tr("Height of Power max above Power min"));

    auto *resetButton = new QPushButton(tr("Reset view"));
    resetButton->setToolTip(tr("Return to the starting view (or double-click the surface)"));

    badge = new QLabel;
    badge->setObjectName(QStringLiteral("spectrum3dBadge"));

    view = new Spectrum3DView;

    auto *controls = new QHBoxLayout;
    controls->addWidget(channelComboBox);
    controls->addWidget(new QLabel(tr("Height:")));
    controls->addWidget(heightSlider);
    controls->addWidget(resetButton);
    controls->addStretch();
    controls->addWidget(badge);
    auto *layout = new QVBoxLayout;
    layout->setContentsMargins(4, 4, 4, 4);
    layout->addLayout(controls);
    layout->addWidget(view, 1);
    hoverLabel = new QLabel(tr("—"));
    hoverLabel->setObjectName(QStringLiteral("spectrum3dHover"));
    hoverLabel->setToolTip(tr("Frequency, time and power of the cell under the pointer"));
    hoverLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(hoverLabel);
    auto *container = new QWidget;
    container->setLayout(layout);
    setWidget(container);

    rebuildTimer.setSingleShot(true);
    rebuildTimer.setInterval(rebuildDelayMs);
    connect(&rebuildTimer, &QTimer::timeout, this, &Spectrum3DPanel::rebuild);
    connect(&watcher, &QFutureWatcher<SpectrumGrid>::finished, this, &Spectrum3DPanel::showGrid);
    connect(channelComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        updateColormap();
        scheduleRebuild();
    });
    connect(heightSlider, &QSlider::valueChanged, this,
            [this](int value) { view->setHeightScale(value / 100.0f); });
    connect(resetButton, &QPushButton::clicked, view, &Spectrum3DView::resetCamera);
    connect(view, &Spectrum3DView::hoverChanged, this, &Spectrum3DPanel::showHover);
    view->setHeightScale(heightSlider->value() / 100.0f);
    updateColormap();
}

Spectrum3DPanel::~Spectrum3DPanel()
{
    ++*generation;
    watcher.waitForFinished();
}

void Spectrum3DPanel::setChannels(const std::vector<Spectrum3DChannel> &newChannels)
{
    channels = newChannels;
    const int previous = channelComboBox->currentIndex();
    {
        QSignalBlocker blocker(channelComboBox);
        channelComboBox->clear();
        for (const auto &channel : channels)
            channelComboBox->addItem(channel.label);
        if (previous >= 0 && previous < channelComboBox->count())
            channelComboBox->setCurrentIndex(previous);
    }
    channelComboBox->setVisible(channels.size() > 1);
    updateColormap();
    scheduleRebuild();
}

bool Spectrum3DPanel::isBuilding() const
{
    return rebuildTimer.isActive() || watcher.isRunning();
}

void Spectrum3DPanel::setVisibleRange(quint64 newFirstSample, quint64 newLastSample)
{
    if (newFirstSample == firstSample && newLastSample == lastSample)
        return;
    firstSample = newFirstSample;
    lastSample = newLastSample;
    scheduleRebuild();
}

void Spectrum3DPanel::setFFTSize(int size)
{
    if (size == fftSize)
        return;
    fftSize = size;
    scheduleRebuild();
}

void Spectrum3DPanel::setPowerMin(int power)
{
    powerMin = power;
    view->setPowerRange(powerMin, powerMax);
}

void Spectrum3DPanel::setPowerMax(int power)
{
    powerMax = power;
    view->setPowerRange(powerMin, powerMax);
}

void Spectrum3DPanel::setChannelTints(const QList<QColor> &newTints)
{
    tints = newTints;
    updateColormap();
}

void Spectrum3DPanel::showEvent(QShowEvent *event)
{
    QDockWidget::showEvent(event);
    // Changes that arrived while hidden were not built.
    scheduleRebuild();
}

void Spectrum3DPanel::scheduleRebuild()
{
    if (isVisible())
        rebuildTimer.start();
}

void Spectrum3DPanel::rebuild()
{
    const int channel = channelComboBox->currentIndex();
    if (channel < 0 || channel >= static_cast<int>(channels.size()) || lastSample <= firstSample)
        return;

    const quint64 current = ++*generation;
    emit gridRequested(channel, firstSample, lastSample, fftSize);

    requestedChannel = channel;
    const auto source = channels[static_cast<size_t>(channel)].source;
    SpectrumGridRequest request;
    request.firstSample = firstSample;
    request.lastSample = lastSample;
    request.fftSize = fftSize;
    request.realSignal = source->realSignal();
    const auto latest = generation;
    watcher.setFuture(QtConcurrent::run([source, request, latest, current] {
        return buildSpectrumGrid(*source, request,
                                 [latest, current] { return latest->load() != current; });
    }));
}

void Spectrum3DPanel::showGrid()
{
    const SpectrumGrid grid = watcher.result();
    if (!grid.complete)
        return;
    shownGrid = grid;
    shownChannel = requestedChannel;
    view->setGrid(grid.rows, grid.columns, grid.dB);
    updateAxes();
    if (grid.sampled) {
        badge->setText(tr("SAMPLED"));
        badge->setToolTip(tr("This window needs more FFTs than the surface builds, so each "
                             "time row holds an even spread of them; short bursts can be "
                             "missed. Zoom in to hold every FFT."));
    } else {
        badge->setText(tr("MAX HOLD"));
        badge->setToolTip(tr("Every FFT in the window is in the surface; each cell holds "
                             "the loudest that falls in it."));
    }
}

void Spectrum3DPanel::updateColormap()
{
    const int channel = channelComboBox->currentIndex();
    view->setColormap(spectrogramColormap(tints.value(channel)));
}

void Spectrum3DPanel::setAbsoluteFrequency(bool absolute)
{
    absoluteFrequency = absolute;
    updateAxes();
}

void Spectrum3DPanel::setFrequencyOverride(double frequencyHz, bool enabled)
{
    frequencyOverrideHz = frequencyHz;
    frequencyOverrideEnabled = enabled;
    updateAxes();
}

void Spectrum3DPanel::updateAxes()
{
    if (shownChannel < 0 || shownChannel >= static_cast<int>(channels.size()))
        return;
    const auto &source = channels[static_cast<size_t>(shownChannel)].source;
    double centreHz = 0.0;
    if (absoluteFrequency) {
        centreHz = frequencyOverrideEnabled ? frequencyOverrideHz
                                            : source->centerFrequencyAt(shownGrid.firstSample);
    }
    shownAxes = spectrumGridAxes(shownGrid, source->rate(), centreHz);
    view->setAxes(shownAxes, !absoluteFrequency);
    view->setChannelLabel(channels[static_cast<size_t>(shownChannel)].label);
}

void Spectrum3DPanel::showHover(bool valid, int row, int column)
{
    if (!valid || row >= shownGrid.rows || column >= shownGrid.columns) {
        hoverLabel->setText(tr("—"));
        emit hoverPointChanged(shownChannel, 0, 0.0, false);
        return;
    }
    const float dB = shownGrid.dB[static_cast<size_t>(row) * shownGrid.columns + column];
    hoverLabel->setText(spectrumHoverText(shownAxes, row, column, dB, !absoluteFrequency));
    const quint64 sample = shownGrid.firstSample
        + static_cast<quint64>((row + 0.5) * shownGrid.samplesPerRow);
    const double offsetHz = shownGrid.lowestOffsetHz
        + (column + 0.5) * (shownGrid.highestOffsetHz - shownGrid.lowestOffsetHz) / shownGrid.columns;
    emit hoverPointChanged(shownChannel, sample, offsetHz, true);
}
