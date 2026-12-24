/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrum3dpanel.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCursor>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QSlider>
#include <QThread>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <system_error>
#include <thread>

#include "playbackclock.h"
#include "spectrogramcolormap.h"
#include "spectrum3dview.h"

namespace {

// Long enough to treat a drag or wheel burst in the spectrogram as one change.
constexpr int rebuildDelayMs = 150;
constexpr int progressIntervalMs = 100;
const int maxRows = SpectrumGridRequest().maxRows;

bool isMaxHold(const SpectrumGrid &grid)
{
    return grid.complete && !grid.sampled && grid.rows > 0;
}

}

// What a build has finished so far, per channel built: its preview, with the rows the full build has replaced.
struct Spectrum3DProgress
{
    std::mutex mutex;
    std::vector<SpectrumGrid> grids;
    std::vector<int> rowsDone;
    bool changed = false;
};

Spectrum3DPanel::Spectrum3DPanel(const QString &title, QWidget *parent)
    : QDockWidget(title, parent), generation(std::make_shared<std::atomic<quint64>>(0))
{
    layoutComboBox = new QComboBox;
    layoutComboBox->setObjectName(QStringLiteral("spectrum3dLayout"));
    layoutComboBox->addItems({tr("Single"), tr("Side by side"), tr("Stacked"), tr("Overlay")});
    layoutComboBox->setToolTip(tr("Show one channel, or every channel shown in the spectrogram "
                                  "side by side, stacked or overlaid. Use Absolute frequency to separate tuned bands."));

    channelComboBox = new QComboBox;
    channelComboBox->setObjectName(QStringLiteral("spectrum3dChannel"));
    channelComboBox->setToolTip(tr("Channel shown in 3D"));

    annotationsComboBox = new QComboBox;
    annotationsComboBox->setObjectName(QStringLiteral("spectrum3dAnnotations"));
    annotationsComboBox->addItems({tr("Off"), tr("Outlines"), tr("Cages")});
    annotationsComboBox->setCurrentIndex(static_cast<int>(AnnotationStyle::Outlines));
    annotationsComboBox->setToolTip(tr("Annotation boxes in 3D: outlines draped on the surface, or cages "
                                       "from the floor to the Height"));
    annotationColorsComboBox = new QComboBox;
    annotationColorsComboBox->setObjectName(QStringLiteral("spectrum3dAnnotationColors"));
    annotationColorsComboBox->addItems({tr("File colours"), tr("Transmitters")});
    annotationColorsComboBox->setEnabled(false);
    annotationColorsComboBox->setToolTip(tr("Box colours: the file's, or one per transmitter (TX), with boxes "
                                            "naming no transmitter in grey"));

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
    view->setAnnotationStyle(AnnotationStyle::Outlines);

    playAction = new QAction(tr("Play"), this);
    playAction->setCheckable(true);
    playAction->setToolTip(tr("Play or pause; the surface follows the playhead while playing"));
    auto *playButton = new QToolButton;
    playButton->setObjectName(QStringLiteral("spectrum3dPlay"));
    playButton->setDefaultAction(playAction);
    speedSlider = new QSlider(Qt::Horizontal);
    speedSlider->setObjectName(QStringLiteral("spectrum3dSpeed"));
    speedSlider->setToolTip(tr("Seconds of recording played per second, 0.001× to 4×; 1× is real time"));
    speedSlider->setRange(0, playbackSpeedSteps);
    speedSlider->setSingleStep(10);
    speedSlider->setPageStep(100);
    speedSlider->setFixedWidth(140);
    speedLabel = new QLabel;
    speedLabel->setObjectName(QStringLiteral("spectrum3dSpeedLabel"));
    setSpeed(1.0);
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
    controls->addWidget(layoutComboBox);
    controls->addWidget(channelComboBox);
    controls->addWidget(new QLabel(tr("Annotations:")));
    controls->addWidget(annotationsComboBox);
    controls->addWidget(annotationColorsComboBox);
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
    transport->addWidget(speedSlider);
    transport->addWidget(speedLabel);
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
    connect(&watcher, &QFutureWatcher<std::vector<SpectrumGrid>>::finished, this, &Spectrum3DPanel::showGrid);
    connect(&frameWatcher, &QFutureWatcher<std::vector<SpectrumGrid>>::finished, this,
            &Spectrum3DPanel::showFrame);
    connect(layoutComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        view->setLayout(currentLayout());
        updateChannelBox();
        scheduleRebuild();
    });
    connect(annotationsComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        view->setAnnotationStyle(static_cast<AnnotationStyle>(index));
    });
    connect(annotationColorsComboBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this] { updateAnnotations(); });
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
    connect(speedSlider, &QSlider::valueChanged, this, [this](int position) {
        const double speed = playbackSpeedAt(position);
        speedLabel->setText(QString::number(speed) + QStringLiteral("×"));
        emit speedChosen(speed);
    });
    connect(loopCheckBox, &QCheckBox::toggled, this, &Spectrum3DPanel::loopingChosen);
    connect(timeScrollBar, &QScrollBar::valueChanged, this, &Spectrum3DPanel::scrollTimeTo);
    // Docked, the spectrogram beside it already shows and moves the window; Alt+wheel still scrolls.
    timeScrollBar->setVisible(isFloating());
    connect(this, &QDockWidget::topLevelChanged, timeScrollBar, &QWidget::setVisible);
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
    channelVisible.assign(channels.size(), true);
    builtGrids.assign(channels.size(), SpectrumGrid());
    builtRowsDone.assign(channels.size(), 0);
    // A build still running is for the old sources.
    requestedChannels.clear();
    std::vector<ShownSurface> kept;
    for (const ShownSurface &surface : surfaces)
        if (static_cast<size_t>(surface.channel) < channels.size())
            kept.push_back(surface);
    if (kept.size() != surfaces.size()) {
        setReadout(false, -1, -1, -1);
        showOnSurfaces(std::move(kept), false);
    }
    const int previous = channelComboBox->currentIndex();
    {
        QSignalBlocker blocker(channelComboBox);
        channelComboBox->clear();
        for (const auto &channel : channels)
            channelComboBox->addItem(channel.label);
        if (previous >= 0 && previous < channelComboBox->count())
            channelComboBox->setCurrentIndex(previous);
    }
    updateChannelBox();
    updateColormap();
    updateTransmitterPalette();
    scheduleRebuild();
    updateTimeScrollBar();
}

void Spectrum3DPanel::setChannelVisible(int channel, bool visible)
{
    if (channel < 0)
        return;
    if (static_cast<size_t>(channel) >= channelVisible.size())
        channelVisible.resize(static_cast<size_t>(channel) + 1, true);
    if (channelVisible[static_cast<size_t>(channel)] == visible)
        return;
    channelVisible[static_cast<size_t>(channel)] = visible;
    if (currentLayout() != SpectrumLayout::Single)
        scheduleRebuild();
}

SpectrumLayout Spectrum3DPanel::currentLayout() const
{
    return static_cast<SpectrumLayout>(layoutComboBox->currentIndex());
}

void Spectrum3DPanel::updateChannelBox()
{
    layoutComboBox->setVisible(channels.size() > 1);
    channelComboBox->setVisible(currentLayout() == SpectrumLayout::Single && channels.size() > 1);
}

std::vector<int> Spectrum3DPanel::wantedChannels() const
{
    std::vector<int> wanted;
    if (currentLayout() != SpectrumLayout::Single) {
        for (size_t channel = 0; channel < channels.size(); ++channel)
            if (channel >= channelVisible.size() || channelVisible[channel])
                wanted.push_back(static_cast<int>(channel));
    }
    // With every channel hidden in the spectrogram, show the channel list's choice rather than nothing.
    const int chosen = channelComboBox->currentIndex();
    if (wanted.empty() && chosen >= 0 && chosen < static_cast<int>(channels.size()))
        wanted.push_back(chosen);
    return wanted;
}

bool Spectrum3DPanel::isBuilding() const
{
    return rebuildTimer.isActive() || gridInFlight || frameInFlight;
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

void Spectrum3DPanel::sampleRateChanged()
{
    // Cached offsets and the duration of a row depend on the source rate, even
    // when the visible sample range and FFT size have not changed.
    builtGrids.assign(channels.size(), SpectrumGrid());
    builtRowsDone.assign(channels.size(), 0);
    requestedChannels.clear();
    progressTimer.stop();
    waterfallRowsShown = false;
    showPlayback(playhead, playbackRunning);
    scheduleRebuild();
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
    bool alreadyEvery = waterfallRowsShown && waterfallRows.first == first && waterfallRows.builtEnd == first + rows;
    for (const ShownSurface &surface : surfaces)
        alreadyEvery = alreadyEvery && isMaxHold(surface.grid);
    if (!alreadyEvery) {
        scheduleRebuild();
        return;
    }
    // Keep them, so a channel shown or hidden later rebuilds only itself.
    builtGrids.assign(channels.size(), SpectrumGrid());
    builtRowsDone.assign(channels.size(), 0);
    builtFirst = firstSample;
    builtLast = lastSample;
    builtFftSize = fftSize;
    for (const ShownSurface &surface : surfaces) {
        builtGrids[static_cast<size_t>(surface.channel)] = surface.grid;
        builtRowsDone[static_cast<size_t>(surface.channel)] = surface.grid.rows;
    }
}

void Spectrum3DPanel::setSpeed(double speed)
{
    QSignalBlocker blocker(speedSlider);
    speedSlider->setValue(playbackSpeedPosition(speed));
    speedLabel->setText(QString::number(std::clamp(speed, slowestPlaybackSpeed, fastestPlaybackSpeed))
                        + QStringLiteral("×"));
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
    const std::vector<int> wanted = wantedChannels();
    if (!following || !isVisible() || frameInFlight || wanted.empty())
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
    frameChannels = wanted;
    frameGeneration = ++*generation;
    std::vector<std::shared_ptr<SampleSource<std::complex<float>>>> sources;
    std::vector<SpectrumGridRequest> requests;
    for (int channel : wanted) {
        sources.push_back(channels[static_cast<size_t>(channel)].source);
        SpectrumGridRequest base;
        base.fftSize = fftSize;
        base.realSignal = sources.back()->realSignal();
        requests.push_back(waterfallRequest(waterfall, step.buildFirst, step.buildEnd, base));
        requests.back().sampleRate = sources.back()->rate();
    }
    const int threads = std::max(1, QThread::idealThreadCount() - 1);
    const auto latest = generation;
    const quint64 current = frameGeneration;
    frameInFlight = true;
    frameWatcher.setFuture(QtConcurrent::run([sources, requests, threads, latest, current] {
        // Channels at once, sharing the threads: a frame's blocks are too small to keep every thread busy one by one.
        const int each = std::max(1, threads / static_cast<int>(sources.size()));
        std::vector<SpectrumGrid> blocks(sources.size());
        std::vector<std::thread> builders;
        const auto build = [&](size_t index) {
            blocks[index] = buildSpectrumGridParallel(*sources[index], requests[index], each, {},
                                                      [latest, current] { return latest->load() != current; },
                                                      SpectrumGridLines::WithinBudget);
        };
        for (size_t index = 0; index < sources.size(); ++index) {
            try {
                builders.emplace_back(build, index);
            } catch (const std::system_error &) {
                // No thread to be had: build this channel here rather than abandon the frame.
                build(index);
            }
        }
        for (std::thread &builder : builders)
            builder.join();
        return blocks;
    }));
}

void Spectrum3DPanel::showFrame()
{
    frameInFlight = false;
    const std::vector<SpectrumGrid> blocks = frameWatcher.result();
    if (!following || generation->load() != frameGeneration) {
        requestFrame();
        return;
    }
    // A read failed: the next tick tries again.
    if (blocks.size() != frameChannels.size()
        || std::any_of(blocks.begin(), blocks.end(), [](const SpectrumGrid &block) { return !block.complete; }))
        return;
    const bool keepHover = waterfallRowsShown;
    std::vector<ShownSurface> next;
    for (size_t index = 0; index < blocks.size(); ++index) {
        const SpectrumGrid &block = blocks[index];
        SpectrumGrid grid = block;
        grid.rows = waterfall.rows;
        grid.firstSample = frameStep.next.first * waterfall.samplesPerRow;
        grid.samplesPerRow = static_cast<double>(waterfall.samplesPerRow);
        std::vector<float> cells;
        if (index < surfaces.size() && surfaces[index].channel == frameChannels[index])
            cells = surfaces[index].grid.dB;
        applyWaterfallStep(waterfall, waterfallRows, frameStep, block.columns, block.dB.data(), cells);
        grid.dB = std::move(cells);
        next.push_back({frameChannels[index], std::move(grid), {}});
    }
    waterfallRows = frameStep.next;
    waterfallRowsShown = true;
    showOnSurfaces(std::move(next), keepHover);
    updateBadge();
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
    const std::vector<int> wanted = wantedChannels();
    if (wanted.empty() || lastSample <= firstSample)
        return;
    if (builtFirst != firstSample || builtLast != lastSample || builtFftSize != fftSize) {
        builtGrids.assign(channels.size(), SpectrumGrid());
        builtRowsDone.assign(channels.size(), 0);
        builtFirst = firstSample;
        builtLast = lastSample;
        builtFftSize = fftSize;
    }
    std::vector<int> toBuild;
    for (int channel : wanted)
        if (!isMaxHold(builtGrids[static_cast<size_t>(channel)]))
            toBuild.push_back(channel);
    if (toBuild.empty()) {
        showOnSurfaces(builtSurfaces(), false);
        updateBadge();
        return;
    }

    const quint64 current = ++*generation;
    for (int channel : toBuild)
        emit gridRequested(channel, firstSample, lastSample, fftSize);

    requestedChannels = toBuild;
    requestedFirst = firstSample;
    requestedLast = lastSample;
    requestedFftSize = fftSize;
    std::vector<std::shared_ptr<SampleSource<std::complex<float>>>> sources;
    std::vector<SpectrumGridRequest> requests;
    for (int channel : toBuild) {
        sources.push_back(channels[static_cast<size_t>(channel)].source);
        SpectrumGridRequest request;
        request.firstSample = firstSample;
        request.lastSample = lastSample;
        request.fftSize = fftSize;
        request.realSignal = sources.back()->realSignal();
        request.sampleRate = sources.back()->rate();
        requests.push_back(request);
    }
    // One core stays free for the interface and the spectrogram's own worker.
    const int threads = std::max(1, QThread::idealThreadCount() - 1);
    const auto latest = generation;
    // Each build has its own progress, so rows from an older build can never reach the surface.
    const auto buildProgress = std::make_shared<Spectrum3DProgress>();
    buildProgress->grids.resize(toBuild.size());
    buildProgress->rowsDone.assign(toBuild.size(), 0);
    progress = buildProgress;
    previewShown = false;
    progressTimer.start();
    gridInFlight = true;
    watcher.setFuture(QtConcurrent::run([sources, requests, threads, latest, current, buildProgress] {
        const auto cancelled = [latest, current] { return latest->load() != current; };
        std::vector<SpectrumGrid> grids(sources.size());
        // Every channel's preview first, so each surface appears before any fills in.
        for (size_t index = 0; index < sources.size(); ++index) {
            grids[index] = buildSpectrumGridParallel(*sources[index], requests[index], threads, {}, cancelled,
                                                     SpectrumGridLines::WithinBudget);
            if (!grids[index].complete)
                return grids;
            std::lock_guard<std::mutex> lock(buildProgress->mutex);
            buildProgress->grids[index] = grids[index];
            buildProgress->changed = true;
        }
        for (size_t index = 0; index < sources.size(); ++index) {
            if (!grids[index].sampled)
                continue;
            grids[index] = buildSpectrumGridParallel(
                *sources[index], requests[index], threads,
                [buildProgress, index](int firstRow, int rowCount, int columns, const float *cells) {
                    std::lock_guard<std::mutex> lock(buildProgress->mutex);
                    std::copy(cells, cells + static_cast<size_t>(rowCount) * columns,
                              buildProgress->grids[index].dB.begin() + static_cast<size_t>(firstRow) * columns);
                    buildProgress->rowsDone[index] += rowCount;
                    buildProgress->changed = true;
                },
                cancelled);
            if (!grids[index].complete)
                return grids;
        }
        return grids;
    }));
}

void Spectrum3DPanel::showProgress()
{
    if (following)
        return;
    std::vector<SpectrumGrid> grids;
    std::vector<int> rowsDone;
    {
        std::lock_guard<std::mutex> lock(progress->mutex);
        if (!progress->changed)
            return;
        progress->changed = false;
        grids = progress->grids;
        rowsDone = progress->rowsDone;
    }
    for (size_t index = 0; index < grids.size() && index < requestedChannels.size() && requestIsCurrent(); ++index) {
        if (grids[index].rows == 0)
            continue;
        const auto channel = static_cast<size_t>(requestedChannels[index]);
        builtGrids[channel] = std::move(grids[index]);
        builtRowsDone[channel] = rowsDone[index];
    }
    showOnSurfaces(builtSurfaces(), previewShown);
    previewShown = true;
    updateBadge();
}

void Spectrum3DPanel::showGrid()
{
    gridInFlight = false;
    progressTimer.stop();
    const std::vector<SpectrumGrid> grids = watcher.result();
    if (following || !requestIsCurrent())
        return;
    bool everyComplete = grids.size() == requestedChannels.size();
    for (size_t index = 0; index < grids.size() && index < requestedChannels.size(); ++index) {
        if (!grids[index].complete) {
            everyComplete = false;
            continue;
        }
        const auto channel = static_cast<size_t>(requestedChannels[index]);
        builtGrids[channel] = grids[index];
        builtRowsDone[channel] = grids[index].rows;
    }
    if (!everyComplete)
        return;
    showOnSurfaces(builtSurfaces(), previewShown);
    updateBadge();
}

bool Spectrum3DPanel::requestIsCurrent() const
{
    return requestedFirst == builtFirst && requestedLast == builtLast && requestedFftSize == builtFftSize;
}

std::vector<Spectrum3DPanel::ShownSurface> Spectrum3DPanel::builtSurfaces() const
{
    std::vector<ShownSurface> built;
    for (int channel : wantedChannels())
        built.push_back({channel, builtGrids[static_cast<size_t>(channel)], {}});
    return built;
}

void Spectrum3DPanel::showOnSurfaces(std::vector<ShownSurface> next, bool keepHover)
{
    view->setSurfaceCount(static_cast<int>(next.size()));
    // The old boxes would be draped on the new grids only to be replaced below.
    for (size_t index = 0; index < next.size(); ++index)
        view->setAnnotations(static_cast<int>(index), {});
    if (next.empty())
        view->setGrid(0, 0, 0, {});
    for (size_t index = 0; index < next.size(); ++index) {
        const SpectrumGrid &grid = next[index].grid;
        const bool sameCells = index < surfaces.size() && surfaces[index].channel == next[index].channel
            && surfaces[index].grid.rows == grid.rows && surfaces[index].grid.columns == grid.columns;
        if (keepHover && sameCells)
            view->setCells(static_cast<int>(index), grid.dB);
        else
            view->setGrid(static_cast<int>(index), grid.rows, grid.columns, grid.dB);
    }
    // Annotation refresh also refreshes the readout. Drop the old cell before
    // replacing the grids and remap any spectrogram hover below.
    if (!keepHover || spectrogramHoverValid)
        setReadout(false, -1, -1, -1);
    surfaces = std::move(next);
    updateColormap();
    updateAxes();
    updateAnnotations();
    if (spectrogramHoverValid)
        showSpectrogramHover(spectrogramHoverChannel, spectrogramHoverSample,
                             spectrogramHoverOffsetHz, true);
    else if (keepHover && readoutRow >= 0)
        // While playing, a still pointer is over a later time: tell the 2D crosshair too.
        showHover(true, readoutSurface, readoutRow, readoutColumn);
}

void Spectrum3DPanel::updateBadge()
{
    if (surfaces.empty())
        return;
    bool everyMaxHold = true;
    int rowsEach = 0;
    int rowsDone = 0;
    for (const ShownSurface &surface : surfaces) {
        const bool maxHold = isMaxHold(surface.grid);
        everyMaxHold = everyMaxHold && maxHold;
        rowsEach = std::max(rowsEach, surface.grid.rows);
        if (maxHold)
            rowsDone += surface.grid.rows;
        else if (!following && static_cast<size_t>(surface.channel) < builtRowsDone.size())
            rowsDone += builtRowsDone[static_cast<size_t>(surface.channel)];
    }
    if (everyMaxHold) {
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
        const qint64 rowsInAll = static_cast<qint64>(rowsEach) * static_cast<qint64>(surfaces.size());
        const int percent = qBound(1, static_cast<int>(100LL * rowsDone / std::max<qint64>(1, rowsInAll)), 99);
        badge->setText(tr("SAMPLED %1%").arg(percent));
        badge->setToolTip(tr("Adding every FFT: %1% of the time rows now hold every one; the "
                             "rest still hold an even spread.").arg(percent));
    }
}

void Spectrum3DPanel::updateColormap()
{
    for (int surface = 0; surface < view->surfaceCount(); ++surface) {
        const int channel = static_cast<size_t>(surface) < surfaces.size()
            ? surfaces[static_cast<size_t>(surface)].channel
            : channelComboBox->currentIndex();
        view->setColormap(surface, spectrogramColormap(tints.value(channel)));
    }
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
    for (size_t index = 0; index < surfaces.size(); ++index) {
        ShownSurface &surface = surfaces[index];
        const auto &source = channels[static_cast<size_t>(surface.channel)].source;
        double centreHz = 0.0;
        if (absoluteFrequency) {
            centreHz = frequencyOverrideEnabled ? frequencyOverrideHz
                                                : source->centerFrequencyAt(surface.grid.firstSample);
        }
        surface.axes = spectrumGridAxes(surface.grid, source->rate(), centreHz);
        view->setAxes(static_cast<int>(index), surface.axes, !absoluteFrequency);
        view->setChannelLabel(static_cast<int>(index), channels[static_cast<size_t>(surface.channel)].label);
    }
}

void Spectrum3DPanel::setAnnotationCommentsEnabled(bool enabled)
{
    annotationCommentsEnabled = enabled;
    if (!enabled)
        QToolTip::hideText();
}

void Spectrum3DPanel::setAnnotationsEnabled(bool enabled)
{
    annotationsEnabled = enabled;
    updateAnnotations();
}

void Spectrum3DPanel::setAnnotationVisibilityFilter(bool enabled, const std::vector<QSet<int>> &visibleIndices)
{
    annotationFilterEnabled = enabled;
    visibleAnnotationIndices = visibleIndices;
    updateAnnotations();
}

void Spectrum3DPanel::refreshAnnotations()
{
    updateTransmitterPalette();
    updateAnnotations();
}

void Spectrum3DPanel::updateTransmitterPalette()
{
    std::vector<const std::vector<Annotation> *> lists;
    for (const auto &channel : channels)
        lists.push_back(&channel.source->annotationList);
    transmitterPalette = transmitterColors(lists);
    QSignalBlocker blocker(annotationColorsComboBox);
    if (transmitterPalette.isEmpty())
        annotationColorsComboBox->setCurrentIndex(static_cast<int>(AnnotationColors::File));
    annotationColorsComboBox->setEnabled(!transmitterPalette.isEmpty());
}

void Spectrum3DPanel::updateAnnotations()
{
    surfaceBoxes.assign(surfaces.size(), {});
    for (size_t index = 0; index < surfaces.size(); ++index) {
        const ShownSurface &surface = surfaces[index];
        if (annotationsEnabled && static_cast<size_t>(surface.channel) < channels.size()) {
            const auto channel = static_cast<size_t>(surface.channel);
            const QSet<int> noneVisible;
            surfaceBoxes[index] = annotationBoxes(
                channels[channel].source->annotationList, annotationFilterEnabled,
                channel < visibleAnnotationIndices.size() ? visibleAnnotationIndices[channel] : noneVisible,
                surface.grid);
            if (annotationColorsComboBox->currentIndex() == static_cast<int>(AnnotationColors::Transmitter))
                colorByTransmitter(surfaceBoxes[index], transmitterPalette);
        }
        view->setAnnotations(static_cast<int>(index), surfaceBoxes[index]);
    }
    if (readoutRow >= 0)
        setReadout(true, readoutSurface, readoutRow, readoutColumn);
}

int Spectrum3DPanel::boxAt(int surface, int row, int column) const
{
    if (surface < 0 || static_cast<size_t>(surface) >= surfaceBoxes.size()
        || annotationsComboBox->currentIndex() == static_cast<int>(AnnotationStyle::Off))
        return -1;
    const SpectrumGrid &grid = surfaces[static_cast<size_t>(surface)].grid;
    return annotationBoxAt(surfaceBoxes[static_cast<size_t>(surface)], grid.rows, grid.columns, row, column);
}

void Spectrum3DPanel::showHover(bool valid, int surface, int row, int column)
{
    const bool onSurface = surface >= 0 && static_cast<size_t>(surface) < surfaces.size();
    const SpectrumGrid *grid = onSurface ? &surfaces[static_cast<size_t>(surface)].grid : nullptr;
    if (!valid || !grid || row >= grid->rows || column >= grid->columns) {
        QToolTip::hideText();
        const int channel = onSurface ? surfaces[static_cast<size_t>(surface)].channel
                                      : (surfaces.empty() ? -1 : surfaces.front().channel);
        setReadout(false, -1, -1, -1);
        emit hoverPointChanged(channel, 0, 0.0, false);
        return;
    }
    setReadout(true, surface, row, column);
    const int box = boxAt(surface, row, column);
    const QString comment =
        box >= 0 ? surfaceBoxes[static_cast<size_t>(surface)][static_cast<size_t>(box)].comment : QString();
    // As in 2D: only with Comments ticked, and not while a drag orbits or pans.
    if (comment.isEmpty() || !annotationCommentsEnabled || QGuiApplication::mouseButtons() != Qt::NoButton)
        QToolTip::hideText();
    else
        QToolTip::showText(QCursor::pos(), comment, view);
    const quint64 sample = grid->firstSample + static_cast<quint64>((row + 0.5) * grid->samplesPerRow);
    const double offsetHz = grid->lowestOffsetHz
        + (column + 0.5) * (grid->highestOffsetHz - grid->lowestOffsetHz) / grid->columns;
    emit hoverPointChanged(surfaces[static_cast<size_t>(surface)].channel, sample, offsetHz, true);
}

void Spectrum3DPanel::showSpectrogramHover(int channel, quint64 sample, double frequencyOffsetHz,
                                           bool valid)
{
    spectrogramHoverValid = valid;
    spectrogramHoverChannel = channel;
    spectrogramHoverSample = sample;
    spectrogramHoverOffsetHz = frequencyOffsetHz;
    int surface = -1;
    for (size_t index = 0; index < surfaces.size(); ++index)
        if (surfaces[index].channel == channel)
            surface = static_cast<int>(index);
    bool onGrid = valid && surface >= 0;
    int row = -1;
    int column = -1;
    if (onGrid) {
        const SpectrumGrid &grid = surfaces[static_cast<size_t>(surface)].grid;
        const double bandHz = grid.highestOffsetHz - grid.lowestOffsetHz;
        onGrid = grid.rows > 0 && grid.columns > 0 && grid.samplesPerRow > 0.0 && bandHz > 0.0
            && sample >= grid.firstSample;
        if (onGrid) {
            row = static_cast<int>(std::floor((sample - grid.firstSample) / grid.samplesPerRow));
            column = static_cast<int>(std::floor((frequencyOffsetHz - grid.lowestOffsetHz) / bandHz * grid.columns));
            onGrid = row < grid.rows && column >= 0 && column < grid.columns;
        }
    }
    view->setMarkerCell(onGrid, surface, row, column);
    setReadout(onGrid, surface, row, column);
}

void Spectrum3DPanel::setReadout(bool valid, int surface, int row, int column)
{
    valid = valid && surface >= 0 && static_cast<size_t>(surface) < surfaces.size();
    if (valid) {
        const auto &grid = surfaces[static_cast<size_t>(surface)].grid;
        valid = row >= 0 && row < grid.rows && column >= 0 && column < grid.columns;
    }
    readoutSurface = valid ? surface : -1;
    readoutRow = valid ? row : -1;
    readoutColumn = valid ? column : -1;
    hoverLabel->setText(valid ? cellReadout(surface, row, column) : tr("—"));
}

QString Spectrum3DPanel::cellReadout(int surface, int row, int column) const
{
    const ShownSurface &shown = surfaces[static_cast<size_t>(surface)];
    const float dB = shown.grid.dB[static_cast<size_t>(row) * shown.grid.columns + column];
    QString text = spectrumHoverText(shown.axes, row, column, dB, !absoluteFrequency);
    if (currentLayout() != SpectrumLayout::Single)
        text.prepend(channels[static_cast<size_t>(shown.channel)].label + QStringLiteral(": "));
    const int box = boxAt(surface, row, column);
    const QString label =
        box >= 0 ? surfaceBoxes[static_cast<size_t>(surface)][static_cast<size_t>(box)].label : QString();
    if (!label.isEmpty())
        text += QStringLiteral("   ") + label;
    return text;
}
