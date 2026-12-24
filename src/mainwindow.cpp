/*
 *  Copyright (C) 2015, Mike Walters <mike@flomp.net>
 *  Copyright (C) 2026, Roy Thompson
 *
 *  This file is part of inspectrum.
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <QMessageBox>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QtWidgets>
#include <QPixmapCache>
#include <QRubberBand>
#include <QScreen>
#include <QWindow>
#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>

#include "annotationdialog.h"
#include "dockpanels.h"
#include "mainwindow.h"
#include "sigmfextension.h"
#include "sigmfnamespace.h"
#ifdef INSPECTRUM_3D_SPECTRUM
#include "spectrum3dpanel.h"
#endif
#include "timelinemagnitude.h"
#include "util.h"

namespace {

constexpr int MaxRecentFiles = 10;

QString existingAbsolutePath(const QString &fileName)
{
    QFileInfo info(fileName);
    if (!info.exists() || !info.isFile())
        return {};
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

QString escapeMenuText(QString text)
{
    return text.replace("&", "&&");
}

QString normalizedRecordingPath(const QString &fileName)
{
    const QFileInfo info(fileName);
    const QString suffix = info.suffix().toLower();
    if (suffix == QStringLiteral("sigmf-meta")
        || suffix == QStringLiteral("sigmf-data")) {
        const QString metadata = info.path() + QLatin1Char('/')
            + info.completeBaseName() + QStringLiteral(".sigmf-meta");
        const QString normalized = existingAbsolutePath(metadata);
        if (!normalized.isEmpty())
            return normalized;
    }
    const QString normalized = existingAbsolutePath(fileName);
    return normalized.isEmpty() ? info.absoluteFilePath() : normalized;
}

QString uniqueChannelLabel(QString label, const QString &qualifier,
                           const QStringList &existing)
{
    if (label.isEmpty())
        label = QStringLiteral("Recording");
    if (!existing.contains(label))
        return label;
    if (!qualifier.isEmpty()) {
        const QString qualified = label + QStringLiteral(" — ") + qualifier;
        if (!existing.contains(qualified))
            return qualified;
        label = qualified;
    }
    const QString base = label;
    int copy = 2;
    while (existing.contains(label))
        label = base + QStringLiteral(" (%1)").arg(copy++);
    return label;
}

}

MainWindow::MainWindow()
{
    setWindowTitle(tr("inspectrum-mc"));
    // Native dock separators can be only a pixel wide, especially on macOS.
    // A wider target makes both the controls edge and annotation top edge
    // straightforward to grab without re-enabling detachable dock title bars.
    setStyleSheet(QStringLiteral(
        "QMainWindow::separator { width: 7px; height: 7px; "
        "background: palette(mid); }"
        "QMainWindow::separator:hover { background: palette(highlight); }"));

    QPixmapCache::setCacheLimit(40960);

    dock = new SpectrogramControls(tr("Controls"), this);
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    addDockWidget(Qt::LeftDockWidgetArea, dock);

    annotationTimeline = new AnnotationTimeline(tr("Annotations"), this);
    addDockWidget(Qt::BottomDockWidgetArea, annotationTimeline);
    annotationTimeline->hide();
    annotationTimeline->toggleViewAction()->setEnabled(false);

    metadataPanel = new MetadataPanel(tr("Metadata"), this);
    addDockWidget(Qt::RightDockWidgetArea, metadataPanel);
    metadataPanel->hide();
    metadataPanel->toggleViewAction()->setEnabled(false);

    periodogramPanel = new PeriodogramPanel(tr("Periodogram"), this);
    addDockWidget(Qt::RightDockWidgetArea, periodogramPanel);
    periodogramPanel->setFloating(true);
    periodogramPanel->hide();
    periodogramPanel->toggleViewAction()->setEnabled(false);
    // Space plays even while the panel is closed, and opens it; Play in another panel does not.
    addAction(periodogramPanel->playAction());
    connect(periodogramPanel->playAction(), &QAction::triggered, this, [this](bool playing) {
        if (playing && periodogramPanel->toggleViewAction()->isEnabled())
            periodogramPanel->show();
    });

    input = std::make_shared<InputSource>();

    plots = new PlotView(input);
    plots->setMinimumHeight(0);
    plots->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    setCentralWidget(plots);
    setupFileMenu();
    QMenu *viewMenu = menuBar()->addMenu(tr("&View"));
    QAction *controlsViewAction = dock->toggleViewAction();
    controlsViewAction->setObjectName(QStringLiteral("controlsViewAction"));
    controlsViewAction->setText(tr("Controls"));
    controlsViewAction->setShortcut(
        QKeySequence(QStringLiteral("Ctrl+Shift+C")));
    viewMenu->addAction(controlsViewAction);
    QAction *annotationsViewAction = annotationTimeline->toggleViewAction();
    annotationsViewAction->setObjectName(
        QStringLiteral("annotationsViewAction"));
    annotationsViewAction->setText(tr("Annotations"));
    annotationsViewAction->setShortcut(
        QKeySequence(QStringLiteral("Ctrl+Shift+A")));
    viewMenu->addAction(annotationsViewAction);
    QAction *metadataViewAction = metadataPanel->toggleViewAction();
    metadataViewAction->setObjectName(QStringLiteral("metadataViewAction"));
    metadataViewAction->setText(tr("Metadata"));
    metadataViewAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+M")));
    viewMenu->addAction(metadataViewAction);
    dock->setMetadataAction(metadataViewAction);
    QAction *periodogramViewAction = periodogramPanel->toggleViewAction();
    periodogramViewAction->setObjectName(QStringLiteral("periodogramViewAction"));
    periodogramViewAction->setText(tr("Periodogram"));
    periodogramViewAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+P")));
    viewMenu->addAction(periodogramViewAction);
#ifdef INSPECTRUM_3D_SPECTRUM
    spectrum3DPanel = new Spectrum3DPanel(tr("3D Spectrum"), this);
    addDockWidget(Qt::RightDockWidgetArea, spectrum3DPanel);
    spectrum3DPanel->setFloating(true);
    spectrum3DPanel->resize(760, 520);
    spectrum3DPanel->hide();
    spectrum3DPanel->toggleViewAction()->setEnabled(false);
    QAction *spectrum3DViewAction = spectrum3DPanel->toggleViewAction();
    spectrum3DViewAction->setObjectName(QStringLiteral("spectrum3DViewAction"));
    spectrum3DViewAction->setText(tr("3D Spectrum"));
    spectrum3DViewAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+D")));
    viewMenu->addAction(spectrum3DViewAction);
    sideBySideAction = viewMenu->addAction(tr("Periodogram and 3D Side by Side"));
    sideBySideAction->setObjectName(QStringLiteral("sideBySideAction"));
    sideBySideAction->setEnabled(false);
    connect(sideBySideAction, &QAction::triggered, this,
            [this] { dockSideBySide(this, periodogramPanel, spectrum3DPanel); });
#endif

    // Connect dock inputs
    connect(dock, &SpectrogramControls::openFiles, this, &MainWindow::openFiles);
    connect(plots, &PlotView::addFileRequested, this, [this]() {
        // Let the spectrogram context menu close before opening another modal
        // window and potentially rebuilding the plots beneath it.
        QTimer::singleShot(0, this, &MainWindow::showAddFilesDialog);
    });
    connect(dock->sampleRate, static_cast<void (QLineEdit::*)(const QString&)>(&QLineEdit::textChanged), this, static_cast<void (MainWindow::*)(QString)>(&MainWindow::setSampleRate));
    connect(dock,
            static_cast<void (SpectrogramControls::*)(int, int, int)>(
                &SpectrogramControls::fftOrZoomChanged),
            plots, &PlotView::setFFTAndZoom);
    connect(dock->powerMaxSlider, &QSlider::valueChanged, plots, &PlotView::setPowerMax);
    connect(dock->powerMinSlider, &QSlider::valueChanged, plots, &PlotView::setPowerMin);
    connect(dock->cursorsCheckBox, &QCheckBox::stateChanged, plots, &PlotView::enableCursors);
    connect(dock->scalesCheckBox, &QCheckBox::stateChanged, plots, &PlotView::enableScales);
    connect(dock, &SpectrogramControls::absoluteFrequencyScaleChanged,
            plots, &PlotView::enableAbsoluteFrequencyScale);
    connect(dock, &SpectrogramControls::fixedFrequencyViewChanged,
            plots, &PlotView::enableFixedFrequencyView);
    connect(dock, &SpectrogramControls::frequencyOverrideChanged,
            plots, &PlotView::setFrequencyOverride);
    connect(dock->annosCheckBox, &QCheckBox::stateChanged, plots, &PlotView::enableAnnotations);
    connect(dock->annosCheckBox, &QCheckBox::stateChanged, dock, &SpectrogramControls::enableAnnotations);
    connect(dock->annosCheckBox, &QCheckBox::stateChanged,
            annotationTimeline, &AnnotationTimeline::setAnnotationsVisible);
    connect(dock->commentsCheckBox, &QCheckBox::stateChanged, plots, &PlotView::enableAnnotationCommentsTooltips);
    connect(dock->cursorSymbolsSpinBox, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), plots, &PlotView::setCursorSegments);
    connect(dock, &SpectrogramControls::collectionChannelVisibilityChanged,
            plots, &PlotView::setCollectionChannelVisible);
    connect(dock, &SpectrogramControls::collectionChannelOrderChanged,
            plots, &PlotView::setCollectionChannelOrder);
    connect(plots, &PlotView::collectionChannelOrderChanged,
            dock, &SpectrogramControls::setCollectionChannelOrder);
    connect(dock, &SpectrogramControls::collectionOverlayChanged,
            plots, &PlotView::setCollectionChannelsOverlaid);
    connect(dock, &SpectrogramControls::collectionOverlayColorizedChanged,
            plots, &PlotView::setCollectionOverlayColorized);
    connect(dock, &SpectrogramControls::collectionOverlayColorModeChanged,
            plots, &PlotView::setCollectionOverlayColorMode);
    connect(annotationTimeline, &AnnotationTimeline::annotationActivated,
            this, [this](quint64 sample, int channel, double frequencyOffsetHz) {
                dock->showCollectionChannel(channel);
                plots->centerOnAnnotation(sample, channel, frequencyOffsetHz);
            });
    connect(annotationTimeline, &AnnotationTimeline::annotationSelectionCleared,
            plots, &PlotView::clearSelectedAnnotation);
    connect(annotationTimeline, &AnnotationTimeline::annotationFilterChanged,
            this, [this]() {
                plots->setAnnotationVisibilityFilter(
                    annotationTimeline->hasActiveFilters(),
                    annotationTimeline->visibleAnnotationIndices());
            });
    connect(plots, &PlotView::annotationActivated,
            annotationTimeline, &AnnotationTimeline::selectAnnotation);
    connect(plots, &PlotView::annotationDrawn, this, &MainWindow::addDrawnAnnotation);
    connect(plots, &PlotView::annotationExtentChanged,
            this, &MainWindow::changeAnnotationExtent);
    connect(plots, &PlotView::annotationMovedToChannel,
            this, &MainWindow::moveAnnotationToChannel);
    // Let the context menu close before a dialog opens or the annotations change.
    connect(plots, &PlotView::annotationEditRequested,
            this, [this](int channel, int annotationIndex) {
                QTimer::singleShot(0, this, [this, channel, annotationIndex]() {
                    editAnnotation(channel, annotationIndex);
                });
            });
    connect(plots, &PlotView::annotationDeleteRequested,
            this, [this](int channel, int annotationIndex) {
                QTimer::singleShot(0, this, [this, channel, annotationIndex]() {
                    deleteAnnotation(channel, annotationIndex);
                });
            });
    connect(annotationTimeline, &AnnotationTimeline::timeActivated,
            plots, &PlotView::centerOnTime);
    connect(annotationTimeline, &AnnotationTimeline::timeRangeActivated,
            plots, &PlotView::zoomToTimeRange);
    connect(annotationTimeline, &AnnotationTimeline::timeRangeMoved,
            plots, &PlotView::moveTimeRangeTo);
    connect(plots, &PlotView::timeZoomExponentRequested,
            dock, &SpectrogramControls::setTimeZoomExponent);
    connect(plots, &PlotView::minimumTimeZoomExponentChanged,
            dock, &SpectrogramControls::setMinimumTimeZoomExponent);
    connect(plots, &PlotView::frequencyInformationChanged,
            dock, &SpectrogramControls::setFrequencyInformation);

    // Connect dock outputs
    connect(plots, &PlotView::timeSelectionChanged, dock, &SpectrogramControls::timeSelectionChanged);
    connect(plots, &PlotView::hoverPositionChanged,
            dock, &SpectrogramControls::setHoverPosition);
    connect(plots, &PlotView::visibleTimeRangeChanged,
            annotationTimeline, &AnnotationTimeline::setVisibleRange);
    connect(plots, &PlotView::zoomIn, dock, &SpectrogramControls::zoomIn);
    connect(plots, &PlotView::zoomOut, dock, &SpectrogramControls::zoomOut);

    // The periodogram follows the spectrogram's settings and channel choices.
    connect(dock,
            static_cast<void (SpectrogramControls::*)(int, int, int)>(
                &SpectrogramControls::fftOrZoomChanged),
            periodogramPanel, [this](int fftSize, int, int) {
                periodogramPanel->setFFTSize(fftSize);
            });
    connect(dock->powerMaxSlider, &QSlider::valueChanged,
            periodogramPanel, &PeriodogramPanel::setPowerMax);
    connect(dock->powerMinSlider, &QSlider::valueChanged,
            periodogramPanel, &PeriodogramPanel::setPowerMin);
    connect(dock, &SpectrogramControls::absoluteFrequencyScaleChanged,
            periodogramPanel, &PeriodogramPanel::setAbsoluteFrequency);
    connect(dock, &SpectrogramControls::frequencyOverrideChanged,
            periodogramPanel, &PeriodogramPanel::setFrequencyOverride);
    connect(dock, &SpectrogramControls::fixedFrequencyViewChanged,
            periodogramPanel, &PeriodogramPanel::setFixedFrequencyView);
    connect(dock, &SpectrogramControls::collectionChannelVisibilityChanged,
            periodogramPanel, &PeriodogramPanel::setChannelVisible);
    connect(plots, &PlotView::hoverPositionChanged,
            periodogramPanel, &PeriodogramPanel::setHoverPosition);
    connect(plots, &PlotView::playheadRequested,
            periodogramPanel, &PeriodogramPanel::pauseAt);
    connect(periodogramPanel, &PeriodogramPanel::playheadMoved,
            plots, &PlotView::setPlayhead);
    QList<QDockWidget *> playheadPanels{periodogramPanel};
#ifdef INSPECTRUM_3D_SPECTRUM
    playheadPanels.push_back(spectrum3DPanel);
#endif
    followAnyDockVisible(playheadPanels, plots, [this](bool visible) { plots->setPlayheadVisible(visible); });

#ifdef INSPECTRUM_3D_SPECTRUM
    // The 3D spectrum shows the spectrogram's visible window with its settings.
    connect(plots, &PlotView::visibleTimeRangeChanged,
            spectrum3DPanel, &Spectrum3DPanel::setVisibleRange);
    connect(dock,
            static_cast<void (SpectrogramControls::*)(int, int, int)>(
                &SpectrogramControls::fftOrZoomChanged),
            spectrum3DPanel, [this](int fftSize, int, int) {
                spectrum3DPanel->setFFTSize(fftSize);
            });
    connect(dock->powerMaxSlider, &QSlider::valueChanged,
            spectrum3DPanel, &Spectrum3DPanel::setPowerMax);
    connect(dock->powerMinSlider, &QSlider::valueChanged,
            spectrum3DPanel, &Spectrum3DPanel::setPowerMin);
    connect(plots, &PlotView::channelColorTintsChanged,
            spectrum3DPanel, &Spectrum3DPanel::setChannelTints);
    connect(dock, &SpectrogramControls::collectionChannelVisibilityChanged,
            spectrum3DPanel, &Spectrum3DPanel::setChannelVisible);
    connect(dock, &SpectrogramControls::absoluteFrequencyScaleChanged,
            spectrum3DPanel, &Spectrum3DPanel::setAbsoluteFrequency);
    connect(dock, &SpectrogramControls::frequencyOverrideChanged,
            spectrum3DPanel, &Spectrum3DPanel::setFrequencyOverride);
    connect(spectrum3DPanel, &Spectrum3DPanel::hoverPointChanged,
            plots, &PlotView::setCrosshair);
    connect(plots, &PlotView::channelHoverChanged,
            spectrum3DPanel, &Spectrum3DPanel::showSpectrogramHover);
    connect(periodogramPanel, &PeriodogramPanel::playheadMoved,
            spectrum3DPanel, &Spectrum3DPanel::setPlayhead);
    // The 3D panel's playback controls drive the one playback the Periodogram runs.
    connect(spectrum3DPanel, &Spectrum3DPanel::playRequested,
            periodogramPanel->playAction(), &QAction::setChecked);
    connect(spectrum3DPanel, &Spectrum3DPanel::speedChosen,
            periodogramPanel, &PeriodogramPanel::setSpeed);
    connect(periodogramPanel, &PeriodogramPanel::speedChanged,
            spectrum3DPanel, &Spectrum3DPanel::setSpeed);
    connect(spectrum3DPanel, &Spectrum3DPanel::loopingChosen,
            periodogramPanel, &PeriodogramPanel::setLooping);
    connect(periodogramPanel, &PeriodogramPanel::loopingChanged,
            spectrum3DPanel, &Spectrum3DPanel::setLooping);
    connect(spectrum3DPanel, &Spectrum3DPanel::timeCentreRequested,
            plots, &PlotView::centerOnTime);
    connect(spectrum3DPanel, &Spectrum3DPanel::playheadRequested,
            periodogramPanel, &PeriodogramPanel::seek);
    connect(dock->annosCheckBox, &QCheckBox::stateChanged, spectrum3DPanel,
            [this](int state) { spectrum3DPanel->setAnnotationsEnabled(state != Qt::Unchecked); });
    connect(dock->commentsCheckBox, &QCheckBox::stateChanged, spectrum3DPanel,
            [this](int state) { spectrum3DPanel->setAnnotationCommentsEnabled(state != Qt::Unchecked); });
    connect(annotationTimeline, &AnnotationTimeline::annotationFilterChanged, this, [this]() {
        spectrum3DPanel->setAnnotationVisibilityFilter(annotationTimeline->hasActiveFilters(),
                                                       annotationTimeline->visibleAnnotationIndices());
    });
#endif

    // Set defaults after making connections so everything is in sync
    dock->setDefaults();

    QSettings settings;
    QSize initialSize = settings.value("WindowSize", QSize(1200, 800)).toSize();
    if (initialSize.isEmpty())
        initialSize = QSize(1200, 800);
    if (auto screen = QGuiApplication::primaryScreen())
        initialSize = initialSize.boundedTo(screen->availableGeometry().size());
    resize(initialSize);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!confirmUnsavedAnnotations()) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
    if (event->isAccepted()) {
        // Preserve the user's normal size when closing maximized or fullscreen.
        QSettings settings;
        settings.setValue("WindowSize", normalGeometry().size());
    }
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (!initialWindowSizeApplied) {
        initialWindowSizeApplied = true;
        if (auto screen = windowHandle()->screen()) {
            // Include native window borders in the screen-space limit.
            const QSize frameSize = frameGeometry().size() - size();
            resize(size().boundedTo(screen->availableGeometry().size() - frameSize));
        }
    }
    // Command-line files are loaded before show(), and macOS may resize the
    // window again shortly after its first layout. Reapply the preferred dock
    // sizes across those initial native layout passes.
    for (int delay : {0, 150, 500}) {
        QTimer::singleShot(delay, this, [this]() { applyInitialDockSizes(); });
    }
}

void MainWindow::applyInitialDockSizes()
{
    resizeDocks({dock}, {std::min(400, std::max(220, width() / 3))},
                Qt::Horizontal);
    const int availableHeight = std::max(210, height() - 80);
    resizeDocks({annotationTimeline},
                {std::min(preferredAnnotationDockHeight - annotationTimeline->hiddenFilterHeight(), availableHeight)},
                Qt::Vertical);
}

void MainWindow::setupFileMenu()
{
    QMenu *fileMenu = menuBar()->addMenu(tr("&File"));
    QAction *openAction = fileMenu->addAction(tr("&Open…"));
    openAction->setShortcut(QKeySequence::Open);
    connect(openAction, &QAction::triggered,
            dock->fileOpenButton, &QPushButton::click);

    QAction *addAction = fileMenu->addAction(tr("&Add file…"));
    addAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+O")));
    connect(addAction, &QAction::triggered,
            this, &MainWindow::showAddFilesDialog);

    recentFilesMenu = fileMenu->addMenu(tr("Open &Recent"));
    connect(recentFilesMenu, &QMenu::aboutToShow,
            this, &MainWindow::updateRecentFilesMenu);

    fileMenu->addSeparator();
    saveAnnotationsAction = fileMenu->addAction(tr("&Save Annotations"));
    saveAnnotationsAction->setObjectName(QStringLiteral("saveAnnotationsAction"));
    saveAnnotationsAction->setShortcut(QKeySequence::Save);
    saveAnnotationsAction->setEnabled(false);
    connect(saveAnnotationsAction, &QAction::triggered, this, [this]() { saveAnnotations(); });

    QSettings settings;
    recentFiles = settings.value("RecentFiles").toStringList();
    updateRecentFilesMenu();
}

void MainWindow::showAddFilesDialog()
{
    QSettings settings;
    QFileDialog fileSelect(this);
    fileSelect.setFileMode(QFileDialog::ExistingFiles);
    fileSelect.setWindowTitle(tr("Add recordings"));
    fileSelect.setNameFilter(tr("All files (*);;"
                "SigMF Collections (*.sigmf-collection);;"
                "SigMF Recordings (*.sigmf-meta *.sigmf-data);;"
                "complex<float> file (*.cfile *.cf32 *.fc32);;"
                "complex<int8> HackRF file (*.cs8 *.sc8 *.c8);;"
                "complex<int16> Fancy file (*.cs16 *.sc16 *.c16);;"
                "complex<uint8> RTL-SDR file (*.cu8 *.uc8)"));

    fileSelect.restoreState(settings.value("OpenFileState").toByteArray());
    const QString lastUsedFilter = settings.value("OpenFileFilter").toString();
    if (!lastUsedFilter.isEmpty())
        fileSelect.selectNameFilter(lastUsedFilter);
    if (!fileSelect.exec())
        return;

    settings.setValue("OpenFileState", fileSelect.saveState());
    settings.setValue("OpenFileFilter", fileSelect.selectedNameFilter());
    const QStringList fileNames = fileSelect.selectedFiles();
    if (!fileNames.isEmpty())
        addFiles(fileNames);
}

void MainWindow::updateRecentFilesMenu()
{
    QStringList availableFiles;
    for (const QString &fileName : recentFiles) {
        const QString path = existingAbsolutePath(fileName);
        if (!path.isEmpty() && !availableFiles.contains(path))
            availableFiles.push_back(path);
        if (availableFiles.size() == MaxRecentFiles)
            break;
    }

    if (availableFiles != recentFiles) {
        recentFiles = availableFiles;
        QSettings settings;
        settings.setValue("RecentFiles", recentFiles);
    }

    recentFilesMenu->clear();
    if (recentFiles.isEmpty()) {
        QAction *emptyAction = recentFilesMenu->addAction(tr("No recent files"));
        emptyAction->setEnabled(false);
        return;
    }

    for (int index = 0; index < recentFiles.size(); ++index) {
        const QString path = recentFiles[index];
        const QFileInfo info(path);
        const QString number = index < 9
            ? QString("&%1").arg(index + 1)
            : QString::number(index + 1);
        const QString label = tr("%1 %2 — %3")
            .arg(number,
                 escapeMenuText(info.fileName()),
                 escapeMenuText(QDir::toNativeSeparators(info.absolutePath())));
        QAction *action = recentFilesMenu->addAction(label);
        action->setData(path);
        action->setToolTip(path);
        connect(action, &QAction::triggered, this,
                [this, path]() { openFile(path); });
    }

    recentFilesMenu->addSeparator();
    QAction *clearAction = recentFilesMenu->addAction(tr("Clear Recent Files"));
    connect(clearAction, &QAction::triggered, this, [this]() {
        recentFiles.clear();
        QSettings settings;
        settings.remove("RecentFiles");
        // Rebuild after the triggering action finishes dispatching.
        QTimer::singleShot(0, this, [this]() { updateRecentFilesMenu(); });
    });
}

void MainWindow::addRecentFile(const QString &fileName)
{
    const QString path = existingAbsolutePath(fileName);
    if (path.isEmpty())
        return;

    recentFiles.removeAll(path);
    recentFiles.prepend(path);
    while (recentFiles.size() > MaxRecentFiles)
        recentFiles.removeLast();

    QSettings settings;
    settings.setValue("RecentFiles", recentFiles);
}

std::vector<AnnotationTimelineEntry> MainWindow::annotationTimelineEntries(
    const std::vector<PlotChannel> &channels) const
{
    std::vector<AnnotationTimelineEntry> entries;
    for (std::size_t channel = 0; channel < channels.size(); ++channel) {
        if (!channels[channel].source)
            continue;
        const QString channelLabel = channels[channel].label.isEmpty()
            ? tr("Recording") : channels[channel].label;
        const auto &annotations = channels[channel].source->annotationList;
        for (std::size_t annotationIndex = 0;
             annotationIndex < annotations.size(); ++annotationIndex) {
            const auto &annotation = annotations[annotationIndex];
            const double frequency =
                (annotation.frequencyRange.minimum + annotation.frequencyRange.maximum) / 2.0;
            entries.push_back({
                static_cast<quint64>(annotation.sampleRange.minimum),
                static_cast<quint64>(annotation.sampleRange.maximum),
                static_cast<int>(channel),
                channelLabel,
                annotation.event,
                annotation.label,
                annotation.comment,
                frequency,
                frequency - annotation.centerFrequency,
                static_cast<int>(annotationIndex),
                annotation.utcTime,
                annotation.transmitterId,
                annotation.protocol,
                annotation.rfChannel,
                annotation.receiverId,
                annotation.advertiser,
                annotation.accessAddress,
            });
        }
    }
    return entries;
}

void MainWindow::updateAnnotationTimeline(
    const std::vector<PlotChannel> &channels, double rate, size_t totalSamples)
{
    currentChannels = channels;
    updateSaveAnnotationsAction();
    std::vector<AnnotationTimelineEntry> entries = annotationTimelineEntries(channels);
    const bool hasStateIntervals = std::any_of(
        entries.begin(), entries.end(), [](const AnnotationTimelineEntry &entry) {
            return entry.event == QStringLiteral("data_invalid")
                || entry.event == QStringLiteral("calibration");
        });
    const bool hasAnnotations = !entries.empty();
    const quint64 magnitudeGeneration = annotationTimeline->setAnnotations(
        std::move(entries), rate, static_cast<quint64>(totalSamples));
    // Without annotations the panel still holds the full-file magnitude
    // overview; it hides its own table and buttons.
    annotationTimeline->toggleViewAction()->setEnabled(true);
    annotationTimeline->setVisible(true);
    // The original fixed 210 px dock works for one or two recordings but
    // compresses a collection overview into unreadable slivers. Give each
    // loaded channel useful initial space while leaving the dock freely
    // resizable afterward.
    const int visibleChannels = std::min<int>(channels.size(), 12);
    preferredAnnotationDockHeight = hasAnnotations
        ? 160 + visibleChannels * 25 + (hasStateIntervals ? 40 : 0)
        : 110 + visibleChannels * 25;
    QTimer::singleShot(0, this, [this]() {
        const int availableHeight = std::max(210, height() - 80);
        resizeDocks({annotationTimeline},
                    {std::min(preferredAnnotationDockHeight - annotationTimeline->hiddenFilterHeight(), availableHeight)},
                    Qt::Vertical);
    });

    struct MagnitudeInput {
        std::shared_ptr<SampleSource<std::complex<float>>> source;
        QString label;
        int channel;
    };
    std::vector<MagnitudeInput> magnitudeInputs;
    for (std::size_t channel = 0; channel < channels.size(); ++channel) {
        if (!channels[channel].source)
            continue;
        magnitudeInputs.push_back({
            channels[channel].source,
            channels[channel].label.isEmpty() ? tr("Recording") : channels[channel].label,
            static_cast<int>(channel),
        });
    }

    using Magnitudes = std::vector<AnnotationTimelineMagnitude>;
    auto watcher = new QFutureWatcher<Magnitudes>(this);
    connect(watcher, &QFutureWatcher<Magnitudes>::finished, this,
            [this, watcher, magnitudeGeneration]() {
                annotationTimeline->setMagnitudes(
                    magnitudeGeneration, watcher->result());
                watcher->deleteLater();
            });
    watcher->setFuture(QtConcurrent::run(
        [magnitudeInputs, totalSamples]() {
            Magnitudes magnitudes;
            magnitudes.reserve(magnitudeInputs.size());
            for (const auto &input : magnitudeInputs) {
                magnitudes.push_back({
                    input.channel,
                    input.label,
                    TimelineMagnitude::summarize(input.source, totalSamples),
                });
            }
            return magnitudes;
        }));
}

void MainWindow::updateMetadataPanel(
    const std::vector<std::shared_ptr<InputSource>> &sources, const QStringList &labels)
{
    std::vector<MetadataRecording> recordings;
    bool hasMetadata = false;
    for (std::size_t index = 0; index < sources.size(); ++index) {
        const QJsonObject metadata = sources[index]->metadata();
        hasMetadata = hasMetadata || !metadata.isEmpty();
        recordings.push_back({labels.value(static_cast<int>(index)), metadata});
    }
    metadataPanel->setRecordings(recordings);
    metadataPanel->toggleViewAction()->setEnabled(hasMetadata);
    if (!hasMetadata)
        metadataPanel->hide();
}

void MainWindow::updatePeriodogramPanel(const std::vector<PlotChannel> &channels, double rate)
{
    std::vector<PeriodogramChannel> periodogramChannels;
    for (const auto &channel : channels)
        periodogramChannels.push_back({channel.source, channel.label});
    periodogramPanel->setChannels(periodogramChannels, rate);
    // Added files keep the channels the user hid.
    for (std::size_t index = 0; index < channels.size(); ++index) {
        const int channel = static_cast<int>(index);
        periodogramPanel->setChannelVisible(channel, plots->isCollectionChannelVisible(channel));
    }
    periodogramPanel->toggleViewAction()->setEnabled(!channels.empty());

#ifdef INSPECTRUM_3D_SPECTRUM
    std::vector<Spectrum3DChannel> spectrum3DChannels;
    for (const auto &channel : channels)
        spectrum3DChannels.push_back({channel.source, channel.label});
    spectrum3DPanel->setChannels(spectrum3DChannels);
    for (std::size_t index = 0; index < channels.size(); ++index) {
        const int channel = static_cast<int>(index);
        spectrum3DPanel->setChannelVisible(channel, plots->isCollectionChannelVisible(channel));
    }
    spectrum3DPanel->toggleViewAction()->setEnabled(!channels.empty());
    sideBySideAction->setEnabled(!channels.empty());
#endif
}

std::shared_ptr<InputSource> MainWindow::inputForChannel(int channel) const
{
    const auto inputs = loadedInputs();
    if (channel < 0 || channel >= static_cast<int>(inputs.size()))
        return nullptr;
    return inputs[static_cast<std::size_t>(channel)];
}

quint64 MainWindow::channelOffset(int channel) const
{
    if (channel < 0 || channel >= static_cast<int>(currentChannels.size()))
        return 0;
    if (auto aligned = std::dynamic_pointer_cast<AlignedSampleSource>(
            currentChannels[static_cast<std::size_t>(channel)].source))
        return aligned->collectionOffset();
    return 0;
}

std::vector<std::shared_ptr<InputSource>> MainWindow::loadedInputs() const
{
    if (!collection)
        return looseInputs;
    std::vector<std::shared_ptr<InputSource>> inputs;
    for (const auto &recording : collection->recordings)
        inputs.push_back(recording.source);
    return inputs;
}

QString MainWindow::annotationDialogTitle(const QString &title, int channel) const
{
    if (currentChannels.size() < 2)
        return title;
    return title + QStringLiteral(" — ") + currentChannels[static_cast<std::size_t>(channel)].label;
}

void MainWindow::addDrawnAnnotation(int channel, quint64 sampleStart, quint64 sampleEnd,
                                    double lowerHz, double upperHz)
{
    const auto source = inputForChannel(channel);
    if (!source || channel >= static_cast<int>(currentChannels.size()))
        return;
    if (!source->canSaveAnnotations()) {
        QMessageBox::information(
            this, tr("Annotations"),
            tr("Annotations are saved into the recording's .sigmf-meta file, "
               "and this recording has none."));
        return;
    }
    const quint64 offset = channelOffset(channel);
    // A channel's recording can start after, or end before, the collection timeline.
    const quint64 first = std::max<quint64>(sampleStart, offset);
    const quint64 last = std::min<quint64>(sampleEnd, offset + source->count());
    if (last <= first) {
        QMessageBox::information(this, tr("Annotations"),
                                 tr("The box is outside this channel's recording."));
        return;
    }

    AnnotationDialog dialog(annotationDialogTitle(tr("New Annotation"), channel),
                            QString(), QString(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    source->addManualAnnotation(static_cast<size_t>(first - offset),
                                static_cast<size_t>(last - first),
                                lowerHz, upperHz, dialog.label(), dialog.notes());
    refreshAnnotations();
}

void MainWindow::editAnnotation(int channel, int annotationIndex)
{
    const auto source = inputForChannel(channel);
    if (!source || channel >= static_cast<int>(currentChannels.size()))
        return;
    const auto &shown = currentChannels[static_cast<std::size_t>(channel)].source->annotationList;
    if (annotationIndex < 0 || annotationIndex >= static_cast<int>(shown.size()))
        return;
    const Annotation annotation = shown[static_cast<std::size_t>(annotationIndex)];
    if (annotation.manualId < 0)
        return;

    AnnotationDialog dialog(annotationDialogTitle(tr("Edit Annotation"), channel),
                            annotation.label, annotation.comment, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    source->updateManualAnnotation(annotation.manualId, dialog.label(), dialog.notes());
    refreshAnnotations();
}

void MainWindow::deleteAnnotation(int channel, int annotationIndex)
{
    const auto source = inputForChannel(channel);
    if (!source || channel >= static_cast<int>(currentChannels.size()))
        return;
    const auto &shown = currentChannels[static_cast<std::size_t>(channel)].source->annotationList;
    if (annotationIndex < 0 || annotationIndex >= static_cast<int>(shown.size()))
        return;
    source->removeManualAnnotation(shown[static_cast<std::size_t>(annotationIndex)].manualId);
    refreshAnnotations();
}

void MainWindow::changeAnnotationExtent(int channel, int annotationIndex,
                                        quint64 sampleStart, quint64 sampleEnd,
                                        double lowerHz, double upperHz)
{
    const auto source = inputForChannel(channel);
    if (!source || channel >= static_cast<int>(currentChannels.size()))
        return;
    const auto &displayed = currentChannels[static_cast<std::size_t>(channel)].source;
    if (annotationIndex < 0
        || annotationIndex >= static_cast<int>(displayed->annotationList.size()))
        return;
    const quint64 offset = channelOffset(channel);
    // Keep the annotation within its own recording on a collection timeline.
    const quint64 first = std::max<quint64>(sampleStart, offset);
    const quint64 last = std::min<quint64>(sampleEnd, offset + source->count());
    if (last > first) {
        source->setManualAnnotationExtent(
            displayed->annotationList[static_cast<std::size_t>(annotationIndex)].manualId,
            static_cast<size_t>(first - offset), static_cast<size_t>(last - first),
            lowerHz, upperHz);
    }
    refreshAnnotations();
}

void MainWindow::moveAnnotationToChannel(int fromChannel, int annotationIndex, int toChannel,
                                         quint64 sampleStart, quint64 sampleEnd,
                                         double lowerHz, double upperHz)
{
    const auto from = inputForChannel(fromChannel);
    const auto to = inputForChannel(toChannel);
    if (!from || !to || fromChannel >= static_cast<int>(currentChannels.size())
        || toChannel >= static_cast<int>(currentChannels.size()))
        return;
    const auto &shown = currentChannels[static_cast<std::size_t>(fromChannel)].source->annotationList;
    if (annotationIndex < 0 || annotationIndex >= static_cast<int>(shown.size()))
        return;
    const Annotation annotation = shown[static_cast<std::size_t>(annotationIndex)];
    if (annotation.manualId < 0)
        return;
    if (!to->canSaveAnnotations()) {
        QMessageBox::information(
            this, tr("Annotations"),
            tr("Annotations are saved into the recording's .sigmf-meta file, "
               "and the channel it was dropped on has none."));
        return;
    }
    const quint64 offset = channelOffset(toChannel);
    const quint64 first = std::max<quint64>(sampleStart, offset);
    const quint64 last = std::min<quint64>(sampleEnd, offset + to->count());
    if (last <= first) {
        QMessageBox::information(this, tr("Annotations"),
                                 tr("The box is outside that channel's recording."));
        return;
    }
    to->addManualAnnotation(static_cast<size_t>(first - offset),
                            static_cast<size_t>(last - first),
                            lowerHz, upperHz, annotation.label, annotation.comment);
    from->removeManualAnnotation(annotation.manualId);
    refreshAnnotations();
}

void MainWindow::refreshAnnotations()
{
    for (const auto &channel : currentChannels) {
        if (auto aligned = std::dynamic_pointer_cast<AlignedSampleSource>(channel.source))
            aligned->refreshAnnotations();
    }
    annotationTimeline->replaceAnnotations(annotationTimelineEntries(currentChannels));
    plots->repaint();
#ifdef INSPECTRUM_3D_SPECTRUM
    spectrum3DPanel->refreshAnnotations();
#endif
    updateSaveAnnotationsAction();
}

bool MainWindow::hasUnsavedAnnotations() const
{
    const auto inputs = loadedInputs();
    return std::any_of(inputs.begin(), inputs.end(),
                       [](const std::shared_ptr<InputSource> &source) {
                           return source->hasUnsavedAnnotations();
                       });
}

bool MainWindow::saveAnnotations()
{
    bool saved = true;
    try {
        for (const auto &source : loadedInputs()) {
            if (source->hasUnsavedAnnotations())
                source->saveAnnotations();
        }
    } catch (const std::exception &error) {
        QMessageBox::critical(this, tr("Save Annotations"), QString::fromLocal8Bit(error.what()));
        saved = false;
    }
    updateSaveAnnotationsAction();
    return saved;
}

bool MainWindow::confirmUnsavedAnnotations()
{
    if (!hasUnsavedAnnotations())
        return true;
    QMessageBox question(QMessageBox::Warning, tr("Unsaved Annotations"),
                         tr("Do you want to save the annotations you added or changed?"),
                         QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
    question.setInformativeText(tr("If you don't save them, your changes will be lost."));
    question.setDefaultButton(QMessageBox::Save);
    switch (question.exec()) {
    case QMessageBox::Save:
        return saveAnnotations();
    case QMessageBox::Discard:
        return true;
    default:
        return false;
    }
}

void MainWindow::updateSaveAnnotationsAction()
{
    if (saveAnnotationsAction)
        saveAnnotationsAction->setEnabled(hasUnsavedAnnotations());
}

void MainWindow::offerSuggestedNamespace(const QStringList &fileNames)
{
    if (SigMFExtension::settled())
        return;
    std::vector<QJsonObject> metadata;
    for (const QString &fileName : fileNames) {
        const auto found = SigMFExtension::metadataOf(fileName);
        metadata.insert(metadata.end(), found.begin(), found.end());
    }
    const QString current = SigMFExtension::prefix();
    const QString suggested = SigMFExtension::suggestedNamespace(metadata, current);
    if (suggested.isEmpty() || declinedNamespaces.contains(suggested))
        return;
    const QString files = fileNames.size() == 1 ? QFileInfo(fileNames.front()).fileName() : tr("These files");
    const auto answer = QMessageBox::question(
        this, tr("SigMF namespace"),
        tr("%1 uses the \"%2\" namespace for its extension fields (such as colours, events and times), "
           "but inspectrum-mc reads \"%3\". Read them as \"%2\" for the rest of this session?")
            .arg(files, suggested, current),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (answer == QMessageBox::Yes) {
        SigMFExtension::prefix() = suggested;
        SigMFExtension::settled() = true;
    } else {
        declinedNamespaces.insert(suggested);
    }
}

void MainWindow::openFile(QString fileName)
{
    if (!confirmUnsavedAnnotations())
        return;
    offerSuggestedNamespace({fileName});

    // Try to parse osmocom_fft filenames and extract the sample rate and center frequency.
    // Example file name: "name-f2.411200e+09-s5.000000e+06-t20160807180210.cfile"
    QRegularExpression rx(QRegularExpression::anchoredPattern("(.*)-f(.*)-s(.*)-.*\\.cfile"));
    QString basename = fileName.section('/',-1,-1);

    auto match = rx.match(basename);
    if (match.hasMatch()) {
        QString centerfreq = match.captured(2);
        QString samplerate = match.captured(3);

        std::stringstream ss(samplerate.toUtf8().constData());

        // Needs to be a double as the number is in scientific format
        double rate;
        ss >> rate;
        if (!ss.fail()) {
            setSampleRate(rate);
        }
    }

    try
    {
        if (fileName.endsWith(".sigmf-collection", Qt::CaseInsensitive)) {
            auto loaded = SigMFCollection::open(fileName);
            dock->resetTimeZoom();
            std::vector<PlotChannel> channels;
            QStringList channelLabels;
            for (const auto &recording : loaded.recordings) {
                channels.push_back({recording.alignedSource, recording.label});
                channelLabels.push_back(recording.label);
            }
            plots->setChannels(channels);
            dock->setCollectionChannels(channelLabels);
            looseInputs.clear();
            looseInputLabels.clear();
            collection.reset(new SigMFCollection(std::move(loaded)));
            std::vector<std::shared_ptr<InputSource>> sources;
            for (const auto &recording : collection->recordings)
                sources.push_back(recording.source);
            updateMetadataPanel(sources, channelLabels);
            setSampleRate(collection->sampleRate);
            updateAnnotationTimeline(
                channels, collection->sampleRate, collection->timelineLength);
            updatePeriodogramPanel(channels, collection->sampleRate);
        } else {
            auto loaded = std::make_shared<InputSource>();
            if (!formatOverride.empty())
                loaded->setFormat(formatOverride);
            loaded->openFile(fileName.toUtf8().constData());
            if (!(loaded->rate() > 0))
                loaded->setSampleRate(dock->sampleRate->text().toDouble());
            dock->resetTimeZoom();
            input = loaded;
            looseInputs = {loaded};
            looseInputLabels = QStringList{QFileInfo(fileName).completeBaseName()};
            collection.reset();
            const std::vector<PlotChannel> channels{
                PlotChannel{input, QString()},
            };
            plots->setChannels(channels);
            dock->setCollectionChannels({});
            updateMetadataPanel(looseInputs, looseInputLabels);
            setSampleRate(input->rate());
            updateAnnotationTimeline(channels, input->rate(), input->count());
            updatePeriodogramPanel(channels, input->rate());
        }
        QString title="%1: %2";
        this->setWindowTitle(title.arg(QApplication::applicationName(),fileName.section('/',-1,-1)));
        addRecentFile(fileName);
    }
    catch (const std::exception &ex)
    {
        QMessageBox msgBox(QMessageBox::Critical, "Inspectrum openFile error", QString("%1: %2").arg(fileName).arg(ex.what()));
        msgBox.exec();
    }
}

void MainWindow::openFiles(QStringList fileNames)
{
    QStringList normalizedFiles;
    for (const QString &fileName : fileNames) {
        const QString normalized = normalizedRecordingPath(fileName);
        if (!normalized.isEmpty() && !normalizedFiles.contains(normalized))
            normalizedFiles.push_back(normalized);
    }
    if (normalizedFiles.isEmpty())
        return;
    if (normalizedFiles.size() == 1) {
        openFile(normalizedFiles.front());
        return;
    }
    if (!confirmUnsavedAnnotations())
        return;
    offerSuggestedNamespace(normalizedFiles);

    try {
        for (const QString &fileName : normalizedFiles) {
            if (fileName.endsWith(".sigmf-collection", Qt::CaseInsensitive))
                throw std::runtime_error(
                    "A SigMF Collection must be opened by itself");
        }

        std::vector<std::shared_ptr<InputSource>> loadedInputs;
        std::vector<size_t> offsets;
        QStringList labels;
        loadedInputs.reserve(normalizedFiles.size());
        offsets.reserve(normalizedFiles.size());
        double commonRate = 0.0;
        size_t timelineLength = 0;

        for (const QString &fileName : normalizedFiles) {
            auto source = std::make_shared<InputSource>();
            if (!formatOverride.empty())
                source->setFormat(formatOverride);
            source->openFile(fileName.toUtf8().constData());

            const double sourceRate = source->rate();
            if (sourceRate > 0.0) {
                if (!(commonRate > 0.0)) {
                    commonRate = sourceRate;
                } else {
                    const double tolerance = std::max(1.0, std::abs(commonRate)) * 1.0e-9;
                    if (std::abs(sourceRate - commonRate) > tolerance) {
                        throw std::runtime_error(
                            QString("Sample-rate mismatch: %1 has %2 Hz; expected %3 Hz")
                                .arg(QFileInfo(fileName).fileName())
                                .arg(QString::number(sourceRate, 'g', 15))
                                .arg(QString::number(commonRate, 'g', 15))
                                .toStdString());
                    }
                }
            }

            const quint64 offset64 = source->collectionOffset();
            if (offset64 > std::numeric_limits<size_t>::max())
                throw std::runtime_error("Recording offset exceeds this platform's range");
            const size_t offset = static_cast<size_t>(offset64);
            if (source->count() > std::numeric_limits<size_t>::max() - offset)
                throw std::runtime_error("Combined recording timeline is too large");
            timelineLength = std::max(timelineLength, offset + source->count());
            offsets.push_back(offset);
            loadedInputs.push_back(std::move(source));

            QString label = QFileInfo(fileName).completeBaseName();
            if (labels.contains(label))
                label += QStringLiteral(" — ") + QFileInfo(fileName).dir().dirName();
            labels.push_back(label);
        }

        if (!(commonRate > 0.0))
            commonRate = dock->sampleRate->text().toDouble();
        if (!(commonRate > 0.0) || !std::isfinite(commonRate))
            throw std::runtime_error(
                "Selected files have no sample-rate metadata; enter a common Sample rate");
        for (const auto &source : loadedInputs) {
            if (!(source->rate() > 0.0))
                source->setSampleRate(commonRate);
        }

        std::vector<PlotChannel> channels;
        channels.reserve(loadedInputs.size());
        for (std::size_t index = 0; index < loadedInputs.size(); ++index) {
            auto aligned = std::make_shared<AlignedSampleSource>(
                loadedInputs[index], offsets[index], timelineLength);
            channels.push_back({std::move(aligned), labels[static_cast<int>(index)]});
        }

        dock->resetTimeZoom();
        collection.reset();
        looseInputs = loadedInputs;
        looseInputLabels = labels;
        input = loadedInputs.front();
        plots->setChannels(channels);
        dock->setCollectionChannels(labels);
        updateMetadataPanel(looseInputs, looseInputLabels);
        setSampleRate(commonRate);
        updateAnnotationTimeline(channels, commonRate, timelineLength);
        updatePeriodogramPanel(channels, commonRate);
        setWindowTitle(tr("%1: %2 files")
            .arg(QApplication::applicationName())
            .arg(normalizedFiles.size()));
        for (const QString &fileName : normalizedFiles)
            addRecentFile(fileName);
    } catch (const std::exception &error) {
        QMessageBox message(
            QMessageBox::Critical, tr("Inspectrum open files error"),
            QString::fromLocal8Bit(error.what()), QMessageBox::Ok, this);
        message.exec();
    }
}

void MainWindow::addFiles(QStringList fileNames)
{
    QStringList normalizedFiles;
    for (const QString &fileName : fileNames) {
        const QString normalized = normalizedRecordingPath(fileName);
        if (!normalized.isEmpty() && !normalizedFiles.contains(normalized))
            normalizedFiles.push_back(normalized);
    }
    if (normalizedFiles.isEmpty())
        return;
    if (!collection && looseInputs.empty()) {
        openFiles(normalizedFiles);
        return;
    }
    offerSuggestedNamespace(normalizedFiles);

    try {
        std::vector<std::shared_ptr<InputSource>> candidateInputs;
        std::vector<size_t> candidateOffsets;
        QStringList candidateLabels;
        size_t timelineLength = 0;
        double commonRate = 0.0;

        const auto validateRate = [&commonRate](double rate, const QString &name) {
            if (!(rate > 0.0))
                return;
            if (!(commonRate > 0.0)) {
                commonRate = rate;
                return;
            }
            const double tolerance = std::max(1.0, std::abs(commonRate)) * 1.0e-9;
            if (std::abs(rate - commonRate) > tolerance) {
                throw std::runtime_error(
                    QString("Sample-rate mismatch: %1 has %2 Hz; expected %3 Hz")
                        .arg(name)
                        .arg(QString::number(rate, 'g', 15))
                        .arg(QString::number(commonRate, 'g', 15))
                        .toStdString());
            }
        };
        const auto appendSource = [&](const std::shared_ptr<InputSource> &source,
                                      quint64 offset64, QString label,
                                      const QString &qualifier) {
            if (offset64 > std::numeric_limits<size_t>::max())
                throw std::runtime_error("Recording offset exceeds this platform's range");
            const size_t offset = static_cast<size_t>(offset64);
            if (source->count() > std::numeric_limits<size_t>::max() - offset)
                throw std::runtime_error("Combined recording timeline is too large");
            validateRate(source->rate(), label);
            label = uniqueChannelLabel(label, qualifier, candidateLabels);
            candidateInputs.push_back(source);
            candidateOffsets.push_back(offset);
            candidateLabels.push_back(label);
            timelineLength = std::max(timelineLength, offset + source->count());
        };

        if (collection) {
            commonRate = collection->sampleRate;
            if (collection->timelineLength > std::numeric_limits<size_t>::max())
                throw std::runtime_error(
                    "Collection timeline exceeds this platform's addressable sample range");
            timelineLength = static_cast<size_t>(collection->timelineLength);
            for (const auto &recording : collection->recordings) {
                appendSource(recording.source, recording.collectionOffset,
                             recording.label, QString());
            }
        } else {
            for (std::size_t index = 0; index < looseInputs.size(); ++index) {
                QString label = index < static_cast<std::size_t>(looseInputLabels.size())
                    ? looseInputLabels[static_cast<int>(index)]
                    : tr("Recording %1").arg(index + 1);
                appendSource(looseInputs[index], looseInputs[index]->collectionOffset(),
                             label, QString());
            }
        }

        for (const QString &fileName : normalizedFiles) {
            const QFileInfo info(fileName);
            if (fileName.endsWith(".sigmf-collection", Qt::CaseInsensitive)) {
                auto addedCollection = SigMFCollection::open(fileName);
                validateRate(addedCollection.sampleRate, info.fileName());
                if (addedCollection.timelineLength
                    > std::numeric_limits<size_t>::max()) {
                    throw std::runtime_error(
                        "Collection timeline exceeds this platform's addressable sample range");
                }
                timelineLength = std::max(
                    timelineLength,
                    static_cast<size_t>(addedCollection.timelineLength));
                for (const auto &recording : addedCollection.recordings) {
                    appendSource(recording.source, recording.collectionOffset,
                                 recording.label, info.completeBaseName());
                }
            } else {
                auto source = std::make_shared<InputSource>();
                if (!formatOverride.empty())
                    source->setFormat(formatOverride);
                source->openFile(fileName.toUtf8().constData());
                appendSource(source, source->collectionOffset(),
                             info.completeBaseName(), info.dir().dirName());
            }
        }

        if (!(commonRate > 0.0))
            commonRate = dock->sampleRate->text().toDouble();
        if (!(commonRate > 0.0) || !std::isfinite(commonRate))
            throw std::runtime_error(
                "The files have no sample-rate metadata; enter a common Sample rate");
        for (const auto &source : candidateInputs) {
            if (!(source->rate() > 0.0))
                source->setSampleRate(commonRate);
        }

        std::vector<PlotChannel> channels;
        channels.reserve(candidateInputs.size());
        for (std::size_t index = 0; index < candidateInputs.size(); ++index) {
            auto aligned = std::make_shared<AlignedSampleSource>(
                candidateInputs[index], candidateOffsets[index], timelineLength);
            channels.push_back({std::move(aligned),
                                candidateLabels[static_cast<int>(index)]});
        }

        plots->setChannels(channels, true);
        dock->setCollectionChannels(candidateLabels, true);
        looseInputs = candidateInputs;
        looseInputLabels = candidateLabels;
        input = looseInputs.front();
        collection.reset();
        updateMetadataPanel(looseInputs, looseInputLabels);
        setSampleRate(commonRate);
        updateAnnotationTimeline(channels, commonRate, timelineLength);
        updatePeriodogramPanel(channels, commonRate);
        setWindowTitle(tr("%1: %2 channels")
            .arg(QApplication::applicationName())
            .arg(candidateInputs.size()));
        for (const QString &fileName : normalizedFiles)
            addRecentFile(fileName);
    } catch (const std::exception &error) {
        QMessageBox message(
            QMessageBox::Critical, tr("Inspectrum add files error"),
            QString::fromLocal8Bit(error.what()), QMessageBox::Ok, this);
        message.exec();
    }
}

void MainWindow::invalidateEvent()
{
    const double rate = collection ? collection->sampleRate : input->rate();
    plots->setSampleRate(rate);

    // Only update the text box if it is not already representing
    // the current value. Otherwise the cursor might jump or the
    // representation might change (e.g. to scientific).
    double currentValue = dock->sampleRate->text().toDouble();
    if(QString::number(rate) != QString::number(currentValue)) {
        setSampleRate(rate);
    }
}

void MainWindow::setSampleRate(QString rate)
{
    auto sampleRate = rate.toDouble();
    if (collection) {
        collection->sampleRate = sampleRate;
        for (auto &recording : collection->recordings)
            recording.source->setSampleRate(sampleRate);
    } else if (!looseInputs.empty()) {
        for (const auto &source : looseInputs)
            source->setSampleRate(sampleRate);
    } else {
        input->setSampleRate(sampleRate);
    }
    plots->setSampleRate(sampleRate);

    annotationTimeline->setSampleRate(sampleRate);
    periodogramPanel->setSampleRate(sampleRate);
#ifdef INSPECTRUM_3D_SPECTRUM
    spectrum3DPanel->sampleRateChanged();
#endif

    // Save the sample rate in settings as we're likely to be opening the same file across multiple runs
    QSettings settings;
    settings.setValue("SampleRate", sampleRate);
}

void MainWindow::setSampleRate(double rate)
{
    dock->sampleRate->setText(QString::number(rate));
}

void MainWindow::setFormat(QString fmt)
{
    formatOverride = fmt.toUtf8().constData();
    input->setFormat(formatOverride);
}
