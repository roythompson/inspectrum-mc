/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrum3dpanel.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollBar>
#include <QScreen>
#include <QMouseEvent>
#include <QSlider>
#include <QThread>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#include <mutex>

#include "playbackclock.h"
#include "spectrogramcolormap.h"
#include "spectrum3dview.h"

namespace {

// Long enough to treat a drag or wheel burst in the spectrogram as one change.
constexpr int rebuildDelayMs = 150;
constexpr int progressIntervalMs = 100;
const int maxRows = SpectrumGridRequest().maxRows;

}

// What a build has finished so far: its preview, with the rows the full build has replaced.
struct Spectrum3DProgress
{
    std::mutex mutex;
    SpectrumGrid grid;
    int rowsDone = 0;
    bool changed = false;
};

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

    playAction = new QAction(tr("Play"), this);
    playAction->setCheckable(true);
    playAction->setToolTip(tr("Play or pause; the surface follows the playhead while playing"));
    auto *playButton = new QToolButton;
    playButton->setObjectName(QStringLiteral("spectrum3dPlay"));
    playButton->setDefaultAction(playAction);
    speedComboBox = new QComboBox;
    speedComboBox->setObjectName(QStringLiteral("spectrum3dSpeed"));
    speedComboBox->setToolTip(tr("Seconds of recording played per second; 1× is real time"));
    for (double speed : playbackSpeeds)
        speedComboBox->addItem(QString::number(speed) + QStringLiteral("×"), speed);
    speedComboBox->setCurrentIndex(speedComboBox->findData(1.0));
    loopCheckBox = new QCheckBox(tr("Loop"));
    loopCheckBox->setObjectName(QStringLiteral("spectrum3dLoop"));
    timeLabel = new QLabel;
    timeLabel->setObjectName(QStringLiteral("spectrum3dTime"));
    timeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    timeScrollBar = new QScrollBar(Qt::Horizontal);
    timeScrollBar->setObjectName(QStringLiteral("spectrum3dTimeScroll"));
    timeScrollBar->setToolTip(tr("Scroll through the recording (or Alt+wheel over the surface); "
                                 "while playing, moves the playhead"));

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
    auto *transport = new QHBoxLayout;
    transport->addWidget(playButton);
    transport->addWidget(speedComboBox);
    transport->addWidget(loopCheckBox);
    transport->addStretch();
    transport->addWidget(timeLabel);
    layout->addLayout(transport);
    layout->addWidget(view, 1);
    layout->addWidget(timeScrollBar);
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
    progressTimer.setInterval(progressIntervalMs);
    connect(&progressTimer, &QTimer::timeout, this, &Spectrum3DPanel::showProgress);
    connect(&watcher, &QFutureWatcher<SpectrumGrid>::finished, this, &Spectrum3DPanel::showGrid);
    connect(&frameWatcher, &QFutureWatcher<SpectrumGrid>::finished, this, &Spectrum3DPanel::showFrame);
    connect(channelComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        updateColormap();
        scheduleRebuild();
    });
    connect(playAction, &QAction::triggered, this, [this](bool playing) {
        emit playRequested(playing);
        // Playback answers through setPlayhead; until it does, show what it last reported.
        QSignalBlocker blocker(playAction);
        playAction->setChecked(playbackRunning);
    });
    connect(speedComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int index) { emit speedChosen(speedComboBox->itemData(index).toDouble()); });
    connect(loopCheckBox, &QCheckBox::toggled, this, &Spectrum3DPanel::loopingChosen);
    connect(timeScrollBar, &QScrollBar::valueChanged, this, &Spectrum3DPanel::scrollTimeTo);
    connect(view, &Spectrum3DView::timeScrolled, this, [this](double steps) {
        timeScrollBar->setValue(timeScrollBar->value() + qRound(steps * timeScrollBar->singleStep()));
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
    frameWatcher.waitForFinished();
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
    updateTimeScrollBar();
}

bool Spectrum3DPanel::isBuilding() const
{
    return rebuildTimer.isActive() || watcher.isRunning() || frameWatcher.isRunning();
}

void Spectrum3DPanel::setVisibleRange(quint64 newFirstSample, quint64 newLastSample)
{
    if (newFirstSample == reportedFirst && newLastSample == reportedLast)
        return;
    const bool zoomed = newLastSample - newFirstSample != reportedLast - reportedFirst;
    reportedFirst = newFirstSample;
    reportedLast = newLastSample;
    if (following) {
        // A page turn changes nothing while playing; a new length is a zoom.
        if (zoomed)
            scheduleRebuild();
    } else {
        firstSample = newFirstSample;
        lastSample = newLastSample;
        scheduleRebuild();
    }
    updateTimeScrollBar();
}

void Spectrum3DPanel::setFFTSize(int size)
{
    if (size == fftSize)
        return;
    fftSize = size;
    scheduleRebuild();
    updateTimeScrollBar();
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

bool Spectrum3DPanel::event(QEvent *event)
{
    // Qt docks a floating panel on a title-bar double-click; maximize it instead.
    // A native title bar sends the non-client event, Qt's own title bar the plain one.
    if (isFloating() && (event->type() == QEvent::NonClientAreaMouseButtonDblClick
                         || event->type() == QEvent::MouseButtonDblClick)) {
        const auto mouseEvent = static_cast<QMouseEvent *>(event);
        const bool onTitleBar = event->type() == QEvent::NonClientAreaMouseButtonDblClick
            || !widget() || mouseEvent->pos().y() < widget()->geometry().top();
        if (mouseEvent->button() == Qt::LeftButton && onTitleBar) {
            toggleFloatingMaximized();
            return true;
        }
    }
    return QDockWidget::event(event);
}

void Spectrum3DPanel::toggleFloatingMaximized()
{
    const QRect frame = frameGeometry();
    const QRect inner = geometry();
    const QMargins decoration(inner.left() - frame.left(), inner.top() - frame.top(),
                              frame.right() - inner.right(), frame.bottom() - inner.bottom());
    const QRect maximized = screen()->availableGeometry().marginsRemoved(decoration);
    if (inner == maximized && geometryBeforeMaximize.isValid()) {
        setGeometry(geometryBeforeMaximize);
        return;
    }
    geometryBeforeMaximize = inner;
    setGeometry(maximized);
}

void Spectrum3DPanel::showEvent(QShowEvent *event)
{
    QDockWidget::showEvent(event);
    // Changes that arrived while hidden were not built.
    scheduleRebuild();
}

void Spectrum3DPanel::setPlayhead(quint64 sample, bool playing)
{
    playhead = sample;
    showPlayback(sample, playing);
    followPlayback(playing);
    updateTimeScrollBar();
}

void Spectrum3DPanel::followPlayback(bool playing)
{
    if (playing) {
        if (!following) {
            following = true;
            ++*generation;
            rebuildTimer.stop();
            progressTimer.stop();
            waterfallRowsShown = false;
        }
        requestFrame();
        return;
    }
    if (!following)
        return;
    following = false;
    const WaterfallLayout layout = waterfallLayout(reportedLast - reportedFirst, fftSize, maxRows);
    if (layout.rows < 1) {
        firstSample = reportedFirst;
        lastSample = reportedLast;
        scheduleRebuild();
        return;
    }
    // Every FFT of the window ending where playback stopped, in the waterfall's own layout.
    const size_t rows = static_cast<size_t>(layout.rows);
    const size_t playedEnd = waterfallPlayedEnd(layout, playhead);
    const size_t first = playedEnd > rows ? playedEnd - rows : 0;
    firstSample = first * layout.samplesPerRow;
    lastSample = firstSample + rows * layout.samplesPerRow;
    const bool alreadyEvery = waterfallRowsShown && !shownGrid.sampled && waterfallRows.first == first
        && waterfallRows.builtEnd == first + rows;
    if (!alreadyEvery)
        scheduleRebuild();
}

void Spectrum3DPanel::setSpeed(double speed)
{
    const int index = speedComboBox->findData(speed);
    QSignalBlocker blocker(speedComboBox);
    if (index >= 0)
        speedComboBox->setCurrentIndex(index);
}

void Spectrum3DPanel::setLooping(bool looping)
{
    QSignalBlocker blocker(loopCheckBox);
    loopCheckBox->setChecked(looping);
}

void Spectrum3DPanel::showPlayback(quint64 sample, bool playing)
{
    playbackRunning = playing;
    {
        QSignalBlocker blocker(playAction);
        playAction->setChecked(playing);
    }
    playAction->setText(playing ? tr("Pause") : tr("Play"));
    const int channel = channelComboBox->currentIndex();
    const double rate = channel >= 0 && channel < static_cast<int>(channels.size())
        ? channels[static_cast<size_t>(channel)].source->rate()
        : 0.0;
    timeLabel->setText(rate > 0.0 ? tr("t = %1 s").arg(sample / rate, 0, 'f', 6)
                                  : tr("sample %1").arg(sample));
}

void Spectrum3DPanel::rangeOnSurface(quint64 &first, quint64 &length) const
{
    if (!following) {
        first = firstSample;
        length = lastSample - firstSample;
        return;
    }
    const WaterfallLayout layout = waterfallLayout(reportedLast - reportedFirst, fftSize, maxRows);
    const size_t rows = static_cast<size_t>(std::max(layout.rows, 0));
    const size_t playedEnd = waterfallPlayedEnd(layout, playhead);
    first = (playedEnd > rows ? playedEnd - rows : 0) * layout.samplesPerRow;
    length = rows * layout.samplesPerRow;
}

void Spectrum3DPanel::updateTimeScrollBar()
{
    if (timeScrollBar->isSliderDown())
        return;
    quint64 total = 0;
    for (const auto &channel : channels)
        total = std::max<quint64>(total, channel.source->count());
    scrollUnit = std::max<quint64>(1, (total + (quint64(1) << 30) - 1) >> 30);
    quint64 first = 0;
    quint64 length = 0;
    rangeOnSurface(first, length);
    const quint64 lastStart = total > length ? total - length : 0;
    QSignalBlocker blocker(timeScrollBar);
    timeScrollBar->setRange(0, static_cast<int>(lastStart / scrollUnit));
    timeScrollBar->setPageStep(std::max(1, static_cast<int>(length / scrollUnit)));
    timeScrollBar->setSingleStep(std::max(1, static_cast<int>(length / 10 / scrollUnit)));
    timeScrollBar->setValue(static_cast<int>(first / scrollUnit));
}

void Spectrum3DPanel::scrollTimeTo(int value)
{
    quint64 first = 0;
    quint64 length = 0;
    rangeOnSurface(first, length);
    first = static_cast<quint64>(value) * scrollUnit;
    if (following)
        emit playheadRequested(first + length);
    else
        emit timeCentreRequested(first + length / 2);
}

void Spectrum3DPanel::requestFrame()
{
    const int channel = channelComboBox->currentIndex();
    if (!following || !isVisible() || frameWatcher.isRunning() || channel < 0
        || channel >= static_cast<int>(channels.size()))
        return;
    if (!waterfallRowsShown)
        waterfall = waterfallLayout(reportedLast - reportedFirst, fftSize, maxRows);
    if (waterfall.rows < 1)
        return;
    const WaterfallStep step = waterfallStep(waterfall, waterfallRowsShown ? &waterfallRows : nullptr,
                                             waterfallPlayedEnd(waterfall, playhead));
    // Nothing new has played yet.
    if (step.buildEnd == step.buildFirst)
        return;

    frameStep = step;
    frameChannel = channel;
    frameGeneration = ++*generation;
    const auto source = channels[static_cast<size_t>(channel)].source;
    SpectrumGridRequest base;
    base.fftSize = fftSize;
    base.realSignal = source->realSignal();
    const SpectrumGridRequest request = waterfallRequest(waterfall, step.buildFirst, step.buildEnd, base);
    const int threads = std::max(1, QThread::idealThreadCount() - 1);
    const auto latest = generation;
    const quint64 current = frameGeneration;
    frameWatcher.setFuture(QtConcurrent::run([source, request, threads, latest, current] {
        return buildSpectrumGridParallel(*source, request, threads, {},
                                         [latest, current] { return latest->load() != current; },
                                         SpectrumGridLines::WithinBudget);
    }));
}

void Spectrum3DPanel::showFrame()
{
    const SpectrumGrid block = frameWatcher.result();
    if (!following || generation->load() != frameGeneration) {
        requestFrame();
        return;
    }
    // A read failed: the next tick tries again.
    if (!block.complete)
        return;
    SpectrumGrid grid = block;
    grid.rows = waterfall.rows;
    grid.firstSample = frameStep.next.first * waterfall.samplesPerRow;
    grid.samplesPerRow = static_cast<double>(waterfall.samplesPerRow);
    std::vector<float> cells = shownGrid.dB;
    applyWaterfallStep(waterfall, waterfallRows, frameStep, block.columns, block.dB.data(), cells);
    grid.dB = std::move(cells);
    const bool keepHover = waterfallRowsShown;
    waterfallRows = frameStep.next;
    waterfallRowsShown = true;
    showOnSurface(grid, frameChannel, keepHover);
    setBadge(grid, grid.sampled ? 0 : grid.rows);
    // The playhead has usually moved on while this frame was built.
    requestFrame();
}

void Spectrum3DPanel::scheduleRebuild()
{
    // Whatever is building is for the old window; stop it now rather than when the new one starts.
    ++*generation;
    if (following) {
        waterfallRowsShown = false;
        requestFrame();
        return;
    }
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
    // One core stays free for the interface and the spectrogram's own worker.
    const int threads = std::max(1, QThread::idealThreadCount() - 1);
    const auto latest = generation;
    // Each build has its own progress, so rows from an older build can never reach the surface.
    const auto buildProgress = std::make_shared<Spectrum3DProgress>();
    progress = buildProgress;
    previewShown = false;
    progressTimer.start();
    watcher.setFuture(QtConcurrent::run([source, request, threads, latest, current, buildProgress] {
        const auto cancelled = [latest, current] { return latest->load() != current; };
        SpectrumGrid preview = buildSpectrumGridParallel(*source, request, threads, {}, cancelled,
                                                         SpectrumGridLines::WithinBudget);
        if (!preview.complete || !preview.sampled)
            return preview;
        {
            std::lock_guard<std::mutex> lock(buildProgress->mutex);
            buildProgress->grid = preview;
            buildProgress->changed = true;
        }
        return buildSpectrumGridParallel(
            *source, request, threads,
            [buildProgress](int firstRow, int rowCount, int columns, const float *cells) {
                std::lock_guard<std::mutex> lock(buildProgress->mutex);
                std::copy(cells, cells + static_cast<size_t>(rowCount) * columns,
                          buildProgress->grid.dB.begin() + static_cast<size_t>(firstRow) * columns);
                buildProgress->rowsDone += rowCount;
                buildProgress->changed = true;
            },
            cancelled);
    }));
}

void Spectrum3DPanel::showProgress()
{
    if (following)
        return;
    SpectrumGrid grid;
    int rowsDone = 0;
    {
        std::lock_guard<std::mutex> lock(progress->mutex);
        if (!progress->changed)
            return;
        progress->changed = false;
        grid = progress->grid;
        rowsDone = progress->rowsDone;
    }
    showOnSurface(grid, requestedChannel, previewShown);
    previewShown = true;
    setBadge(grid, rowsDone);
}

void Spectrum3DPanel::showGrid()
{
    progressTimer.stop();
    const SpectrumGrid grid = watcher.result();
    if (!grid.complete || following)
        return;
    showOnSurface(grid, requestedChannel, previewShown);
    setBadge(grid, grid.rows);
}

void Spectrum3DPanel::showOnSurface(const SpectrumGrid &grid, int channel, bool keepHover)
{
    shownGrid = grid;
    shownChannel = channel;
    if (keepHover)
        view->setCells(grid.dB);
    else
        view->setGrid(grid.rows, grid.columns, grid.dB);
    updateAxes();
    if (spectrogramHoverValid)
        showSpectrogramHover(spectrogramHoverChannel, spectrogramHoverSample,
                             spectrogramHoverOffsetHz, true);
    else if (keepHover && readoutRow >= 0)
        // While playing, a still pointer is over a later time: tell the 2D crosshair too.
        showHover(true, readoutRow, readoutColumn);
}

void Spectrum3DPanel::setBadge(const SpectrumGrid &grid, int rowsDone)
{
    if (!grid.sampled) {
        badge->setText(tr("MAX HOLD"));
        badge->setToolTip(tr("Every FFT in the window is in the surface; each cell holds "
                             "the loudest that falls in it."));
    } else if (following) {
        badge->setText(tr("SAMPLED"));
        badge->setToolTip(tr("While playing, each time row holds an even spread of FFTs, so short "
                             "bursts can be missed. Pause to add every one."));
    } else if (rowsDone == 0) {
        badge->setText(tr("SAMPLED"));
        badge->setToolTip(tr("A first look: each time row holds an even spread of FFTs, so "
                             "short bursts can be missed. Every FFT is being added."));
    } else {
        // 100% would claim MAX HOLD before the last row is in.
        const int percent = qBound(1, static_cast<int>(100LL * rowsDone / grid.rows), 99);
        badge->setText(tr("SAMPLED %1%").arg(percent));
        badge->setToolTip(tr("Adding every FFT: %1% of the time rows now hold every one; the "
                             "rest still hold an even spread.").arg(percent));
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
        setReadout(false, -1, -1);
        emit hoverPointChanged(shownChannel, 0, 0.0, false);
        return;
    }
    setReadout(true, row, column);
    const quint64 sample = shownGrid.firstSample
        + static_cast<quint64>((row + 0.5) * shownGrid.samplesPerRow);
    const double offsetHz = shownGrid.lowestOffsetHz
        + (column + 0.5) * (shownGrid.highestOffsetHz - shownGrid.lowestOffsetHz) / shownGrid.columns;
    emit hoverPointChanged(shownChannel, sample, offsetHz, true);
}

void Spectrum3DPanel::showSpectrogramHover(int channel, quint64 sample, double frequencyOffsetHz,
                                           bool valid)
{
    spectrogramHoverValid = valid;
    spectrogramHoverChannel = channel;
    spectrogramHoverSample = sample;
    spectrogramHoverOffsetHz = frequencyOffsetHz;
    const double bandHz = shownGrid.highestOffsetHz - shownGrid.lowestOffsetHz;
    bool onGrid = valid && channel == shownChannel && shownGrid.rows > 0 && shownGrid.columns > 0
        && shownGrid.samplesPerRow > 0.0 && bandHz > 0.0 && sample >= shownGrid.firstSample;
    int row = -1;
    int column = -1;
    if (onGrid) {
        row = static_cast<int>(std::floor((sample - shownGrid.firstSample) / shownGrid.samplesPerRow));
        column = static_cast<int>(std::floor(
            (frequencyOffsetHz - shownGrid.lowestOffsetHz) / bandHz * shownGrid.columns));
        onGrid = row < shownGrid.rows && column >= 0 && column < shownGrid.columns;
    }
    view->setMarkerCell(onGrid, row, column);
    setReadout(onGrid, row, column);
}

void Spectrum3DPanel::setReadout(bool valid, int row, int column)
{
    readoutRow = valid ? row : -1;
    readoutColumn = valid ? column : -1;
    hoverLabel->setText(valid ? cellReadout(row, column) : tr("—"));
}

QString Spectrum3DPanel::cellReadout(int row, int column) const
{
    const float dB = shownGrid.dB[static_cast<size_t>(row) * shownGrid.columns + column];
    return spectrumHoverText(shownAxes, row, column, dB, !absoluteFrequency);
}
