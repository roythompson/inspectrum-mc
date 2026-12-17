/*
 *  Copyright (C) 2015-2016, Mike Walters <mike@flomp.net>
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

#include "plotview.h"
#include <algorithm>
#include <iostream>
#include <limits>
#include <fstream>
#include <QtGlobal>
#include <QApplication>
#include <QClipboard>
#include <QDebug>
#include <QFileDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QMenu>
#include <QPainter>
#include <QProgressDialog>
#include <QRadioButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QToolTip>
#include <QVBoxLayout>
#include "collectionchannelcolor.h"
#include "plots.h"
#include "spectrogramdecimation.h"

PlotView::PlotView(std::shared_ptr<SampleSource<std::complex<float>>> input)
    : cursors(this), viewRange({0, 0})
{
    setDragMode(QGraphicsView::ScrollHandDrag);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setMouseTracking(true);
    // QGraphicsView receives pointer events through its viewport.  Enabling
    // tracking only on the outer scroll-area widget is not sufficient on all
    // Qt/platform combinations (notably macOS after dock relayouts).
    viewport()->setMouseTracking(true);
    enableCursors(false);
    connect(&cursors, &Cursors::cursorsMoved, this, &PlotView::cursorsMoved);
    channelDragScrollTimer.setInterval(30);
    connect(&channelDragScrollTimer, &QTimer::timeout,
            this, &PlotView::autoScrollChannelDrag);

    enableScales(true);
    enableAnnotations(true);
    enableAnnotationCommentsTooltips(true);
    setChannels({PlotChannel{std::move(input), QString()}});
}

void PlotView::setChannels(const std::vector<PlotChannel> &channels,
                           bool preserveLayout)
{
    const auto previousMode = channelLayout.mode();
    std::vector<bool> previousVisibility(channelLayout.channelCount());
    for (std::size_t channel = 0; channel < previousVisibility.size(); ++channel)
        previousVisibility[channel] = channelLayout.isVisible(channel);
    const auto previousOrder = channelLayout.displayOrder();
    const bool previousColorized = collectionOverlayColorized;
    const auto previousColorMode = collectionOverlayColorMode;
    zoomWindowActive = false;
    annotationBoxActive = false;
    annotationResizeActive = false;
    annotationEdgeCursorShown = false;
    draggedChannel = -1;
    channelDropBefore = -1;
    channelHeaderHovered = false;
    channelDragScrollTimer.stop();
    viewport()->unsetCursor();
    clearHoverPosition();
    if (mainSampleSource)
        mainSampleSource->unsubscribe(this);
    plots.clear();
    spectrogramPlots.clear();
    mainSampleSource.reset();
    channelLayout.reset(0);
    collectionOverlayColorized = preserveLayout ? previousColorized : false;
    collectionOverlayColorMode = preserveLayout
        ? previousColorMode : CollectionOverlayColorMode::DominantChannel;
    if (channels.empty()) {
        emit frequencyInformationChanged(false, 0.0, !preserveLayout);
        updateTimeZoomRange();
        viewport()->update();
        return;
    }

    for (const auto &channel : channels) {
        if (!channel.source)
            continue;
        if (!mainSampleSource)
            mainSampleSource = channel.source;
        auto spectrogram = new SpectrogramPlot(channel.source);
        const int channelIndex = static_cast<int>(spectrogramPlots.size());
        connect(spectrogram, &SpectrogramPlot::annotationActivated,
                this, [this, channelIndex](int annotationIndex, quint64 sample,
                                           double frequencyOffsetHz) {
                    emit annotationActivated(sample, channelIndex,
                                             frequencyOffsetHz, annotationIndex);
                });
        spectrogram->setChannelLabel(channel.label);
        spectrogram->setFFTSize(fftSize);
        spectrogram->setZoomLevel(zoomLevel);
        spectrogram->setTimeDecimation(timeDecimation);
        spectrogram->setPowerMin(powerMin);
        spectrogram->setPowerMax(powerMax);
        spectrogram->setSampleRate(sampleRate > 0 ? sampleRate : channel.source->rate());
        spectrogram->enableScales(timeScaleEnabled);
        spectrogram->enableAbsoluteFrequencyScale(absoluteFrequencyScaleEnabled);
        spectrogram->enableAnnotations(annotationsEnabled);
        spectrogram->setAnnotationVisibilityFilter(
            annotationVisibilityFilterEnabled,
            channelIndex < static_cast<int>(visibleAnnotationIndices.size())
                ? visibleAnnotationIndices[static_cast<std::size_t>(channelIndex)]
                : QSet<int>());
        spectrogramPlots.push_back(spectrogram);
        addPlot(spectrogram);
    }
    channelLayout.reset(spectrogramPlots.size());
    if (preserveLayout) {
        channelLayout.setMode(previousMode);
        for (std::size_t channel = 0;
             channel < previousVisibility.size()
                 && channel < spectrogramPlots.size(); ++channel) {
            channelLayout.setVisible(channel, previousVisibility[channel]);
        }
        // Added files keep the user's order and join at the bottom.
        std::vector<std::size_t> order;
        for (std::size_t channel : previousOrder) {
            if (channel < spectrogramPlots.size())
                order.push_back(channel);
        }
        for (std::size_t channel = previousOrder.size();
             channel < spectrogramPlots.size(); ++channel)
            order.push_back(channel);
        channelLayout.setDisplayOrder(order);
    }
    updateChannelLabelRows();
    updateChannelColorTints();
    updateFixedFrequencyView();
    if (!mainSampleSource) {
        emit frequencyInformationChanged(false, 0.0, !preserveLayout);
        updateTimeZoomRange();
        viewport()->update();
        return;
    }
    const bool hasFrequency = std::all_of(
        channels.begin(), channels.end(), [](const PlotChannel &channel) {
            return channel.source && channel.source->hasFrequencyInformation();
        });
    emit frequencyInformationChanged(
        hasFrequency,
        hasFrequency ? mainSampleSource->centerFrequencyAt(0) : 0.0,
        !preserveLayout);
    mainSampleSource->subscribe(this);
    invalidateEvent();
    updateView();
    updateTimeZoomRange();
}

void PlotView::addPlot(Plot *plot)
{
    plots.emplace_back(plot);
    connect(plot, &Plot::repaint, this, &PlotView::repaint);
}

void PlotView::mouseMoveEvent(QMouseEvent *event)
{
    updateAnnotationTooltip(event);
    QGraphicsView::mouseMoveEvent(event);
}

void PlotView::mouseReleaseEvent(QMouseEvent *event)
{
    // This is used to show the tooltip again on drag release if the mouse is
    // hovering over an annotation.
    updateAnnotationTooltip(event);
    QGraphicsView::mouseReleaseEvent(event);
}

void PlotView::updateAnnotationTooltip(QMouseEvent *event)
{
    // If there are any mouse buttons pressed, we assume
    // that the plot is being dragged and hide the tooltip.
    bool isDrag = event->buttons() != Qt::NoButton;
    if (!annotationCommentsEnabled || isDrag)  {
        QToolTip::hideText();
    } else {
        QString *comment = nullptr;
        if (event->pos().y() < timeRulerHeight()) {
            QToolTip::hideText();
            return;
        }
        const auto positioned = positionedPlots();
        for (auto placement = positioned.rbegin(); placement != positioned.rend(); ++placement) {
            const int plotY = plotViewportY(placement->y);
            if (event->pos().y() >= plotY &&
                event->pos().y() < plotY + placement->plot->height()) {
                auto spectrogram = dynamic_cast<SpectrogramPlot *>(placement->plot);
                if (spectrogram && spectrogram->isAnnotationsEnabled()) {
                    QMouseEvent localEvent(
                        event->type(), QPoint(event->pos().x(), event->pos().y() - plotY),
                        event->button(), event->buttons(), event->modifiers());
                    comment = spectrogram->mouseAnnotationComment(&localEvent);
                }
                if (comment != nullptr)
                    break;
            }
        }
        if (comment != nullptr) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
            QToolTip::showText(event->globalPosition().toPoint(), *comment);
#else
            QToolTip::showText(event->globalPos(), *comment);
#endif
        } else {
            QToolTip::hideText();
        }
    }
}

void PlotView::updateHoverPosition(QMouseEvent *event)
{
    if (!mainSampleSource || mainSampleSource->count() == 0 || !(sampleRate > 0.0)
        || event->pos().x() < 0 || event->pos().x() >= viewport()->width()
        || event->pos().y() < timeRulerHeight()) {
        clearHoverPosition();
        return;
    }

    const auto positioned = positionedPlots();
    for (const auto &placement : positioned) {
        if (!placement.primary)
            continue;
        const int plotY = plotViewportY(placement.y);
        if (event->pos().y() < plotY
            || event->pos().y() >= plotY + placement.plot->height())
            continue;

        const size_t lastSample = mainSampleSource->count() - 1;
        const size_t firstSample = std::min(viewRange.minimum, lastSample);
        const size_t requestedOffset = static_cast<size_t>(event->pos().x())
            * samplesPerColumn() + samplesPerColumn() / 2;
        const size_t sample = firstSample
            + std::min(requestedOffset, lastSample - firstSample);
        auto *spectrogram = static_cast<SpectrogramPlot *>(placement.plot);
        const double frequency = spectrogram->frequencyAtPixel(
            event->pos().y() - plotY, sample,
            absoluteFrequencyScaleEnabled);
        // The column's first sample, not its midpoint, picks the column that is drawn here.
        const size_t columnSample = firstSample + std::min(
            static_cast<size_t>(event->pos().x()) * samplesPerColumn(),
            lastSample - firstSample);
        emit hoverPositionChanged(
            static_cast<quint64>(sample), sample / sampleRate, frequency,
            spectrogram->utcTimeAt(sample), true,
            spectrogram->powerAtPixel(event->pos().y() - plotY, columnSample));
        const auto channel = std::find(spectrogramPlots.begin(), spectrogramPlots.end(), spectrogram)
            - spectrogramPlots.begin();
        emit channelHoverChanged(static_cast<int>(channel), static_cast<quint64>(sample),
            spectrogram->frequencyAtPixel(event->pos().y() - plotY, sample, false), true);
        return;
    }
    clearHoverPosition();
}

void PlotView::clearHoverPosition()
{
    emit hoverPositionChanged(0, 0.0, 0.0, QString(), false,
                              std::numeric_limits<double>::quiet_NaN());
    emit channelHoverChanged(-1, 0, 0.0, false);
}

bool PlotView::isPrimaryPlot(const Plot *plot) const
{
    return std::any_of(spectrogramPlots.begin(), spectrogramPlots.end(),
        [plot](const SpectrogramPlot *spectrogram) { return spectrogram == plot; });
}

std::vector<PlotView::PositionedPlot> PlotView::positionedPlots() const
{
    std::vector<PositionedPlot> positioned;
    int y = 0;

    if (channelLayout.mode() == CollectionChannelLayout::Mode::Overlay) {
        int overlaidHeight = 0;
        for (std::size_t index = 0; index < spectrogramPlots.size(); ++index) {
            if (!channelLayout.isVisible(index))
                continue;
            positioned.push_back({spectrogramPlots[index], 0, true});
            overlaidHeight = std::max(overlaidHeight, spectrogramPlots[index]->height());
        }
        y = overlaidHeight;
    } else {
        for (std::size_t index : channelLayout.displayOrder()) {
            if (!channelLayout.isVisible(index))
                continue;
            positioned.push_back({spectrogramPlots[index], y, true});
            y += spectrogramPlots[index]->height();
        }
    }

    for (const auto &plot : plots) {
        if (isPrimaryPlot(plot.get()))
            continue;
        positioned.push_back({plot.get(), y, false});
        y += plot->height();
    }
    return positioned;
}

Plot *PlotView::plotAt(int viewportY) const
{
    if (viewportY < timeRulerHeight())
        return nullptr;
    const int contentY = viewportY - timeRulerHeight()
        + verticalScrollBar()->value();
    const auto positioned = positionedPlots();
    for (auto placement = positioned.rbegin(); placement != positioned.rend(); ++placement) {
        if (contentY >= placement->y &&
            contentY < placement->y + placement->plot->height())
            return placement->plot;
    }
    return nullptr;
}

int PlotView::timeRulerHeight() const
{
    return timeScaleEnabled ? 36 : 0;
}

int PlotView::plotViewportY(int contentY) const
{
    return timeRulerHeight() + contentY - verticalScrollBar()->value();
}

void PlotView::updateChannelLabelRows()
{
    int visibleRow = 0;
    for (std::size_t index = 0; index < spectrogramPlots.size(); ++index) {
        const bool visible = channelLayout.isVisible(index);
        spectrogramPlots[index]->setChannelLabelRow(
            channelLayout.mode() == CollectionChannelLayout::Mode::Overlay && visible
                ? visibleRow++ : 0);
    }
}

void PlotView::updateChannelColorTints()
{
    const bool colorized = collectionOverlayColorized;
    const bool rgbMix = channelLayout.mode() == CollectionChannelLayout::Mode::Overlay
        && collectionOverlayColorMode == CollectionOverlayColorMode::RgbMix;
    QList<QColor> tints;
    for (std::size_t index = 0; index < spectrogramPlots.size(); ++index) {
        const char *color = rgbMix ? collectionRgbChannelColorName(index)
                                   : collectionChannelColorName(index);
        tints.append(colorized ? QColor(color) : QColor());
        spectrogramPlots[index]->setColorTint(tints.last());
    }
    emit channelColorTintsChanged(tints);
}

bool PlotView::beginZoomWindow(QMouseEvent *event)
{
    // Qt maps ControlModifier to the platform's primary shortcut modifier:
    // Command on macOS and Ctrl on Windows/Linux.
    if (event->button() != Qt::LeftButton
        || !(event->modifiers() & Qt::ControlModifier))
        return false;

    const auto positioned = positionedPlots();
    bool hitPrimarySpectrogram = false;
    bool havePrimarySpectrogram = false;
    int spectrogramTop = 0;
    int spectrogramBottom = 0;
    for (const auto &placement : positioned) {
        if (!placement.primary)
            continue;
        const int plotTop = plotViewportY(placement.y);
        const int plotBottom = plotTop + placement.plot->height() - 1;
        hitPrimarySpectrogram = hitPrimarySpectrogram
            || (event->pos().y() >= plotTop && event->pos().y() <= plotBottom);
        if (!havePrimarySpectrogram) {
            spectrogramTop = plotTop;
            spectrogramBottom = plotBottom;
            havePrimarySpectrogram = true;
        } else {
            spectrogramTop = std::min(spectrogramTop, plotTop);
            spectrogramBottom = std::max(spectrogramBottom, plotBottom);
        }
    }
    if (!hitPrimarySpectrogram || !havePrimarySpectrogram)
        return false;

    zoomWindowPlotTop = spectrogramTop;
    zoomWindowPlotHeight = spectrogramBottom - spectrogramTop + 1;
    zoomWindowStart = QPoint(
        clamp(event->pos().x(), 0, std::max(0, viewport()->width() - 1)),
        spectrogramTop);
    zoomWindowCurrent = QPoint(zoomWindowStart.x(), spectrogramBottom);
    zoomWindowActive = true;
    viewport()->setCursor(Qt::SizeHorCursor);
    viewport()->update();
    return true;
}

void PlotView::updateZoomWindow(QMouseEvent *event)
{
    if (!zoomWindowActive)
        return;
    zoomWindowCurrent = QPoint(
        clamp(event->pos().x(), 0, std::max(0, viewport()->width() - 1)),
        zoomWindowPlotTop + zoomWindowPlotHeight - 1);
    viewport()->update();
}

void PlotView::finishZoomWindow(QMouseEvent *event)
{
    if (!zoomWindowActive)
        return;
    updateZoomWindow(event);
    const QPoint start = zoomWindowStart;
    const QPoint end = zoomWindowCurrent;
    zoomWindowActive = false;
    viewport()->unsetCursor();

    if (std::abs(end.x() - start.x()) < 4) {
        zoomPos = clamp(start.x(), 0, std::max(0, viewport()->width() - 1));
        zoomSample = columnToSample(
            horizontalScrollBar()->value() + zoomPos);
        emit zoomOut();
        viewport()->update();
        return;
    }

    const int left = std::min(start.x(), end.x());
    const int right = std::max(start.x(), end.x());
    const quint64 sampleStart = static_cast<quint64>(columnToSample(
        horizontalScrollBar()->value() + left));
    const quint64 sampleEnd = static_cast<quint64>(columnToSample(
        horizontalScrollBar()->value() + right + 1));

    zoomToTimeRange(sampleStart, sampleEnd, 0);
}

void PlotView::paintZoomWindow(QPainter &painter)
{
    if (!zoomWindowActive)
        return;
    const QRect selection(zoomWindowStart, zoomWindowCurrent);
    const QRect normalized = selection.normalized();
    painter.save();
    painter.setClipRect(viewport()->rect());
    painter.fillRect(normalized, QColor(40, 150, 255, 50));
    painter.setPen(QPen(QColor(80, 185, 255), 2, Qt::SolidLine));
    painter.drawRect(normalized);
    painter.restore();
}

bool PlotView::beginAnnotationBox(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton
        || !(event->modifiers() & Qt::ShiftModifier)
        || (event->modifiers() & Qt::ControlModifier)
        || event->pos().y() < timeRulerHeight())
        return false;

    const auto positioned = positionedPlots();
    for (auto placement = positioned.rbegin(); placement != positioned.rend(); ++placement) {
        if (!placement->primary)
            continue;
        const QRect plotRect(0, plotViewportY(placement->y),
                             viewport()->width(), placement->plot->height());
        if (!plotRect.contains(event->pos()))
            continue;
        const auto found = std::find(spectrogramPlots.begin(), spectrogramPlots.end(),
                                     placement->plot);
        annotationBoxChannel = static_cast<int>(found - spectrogramPlots.begin());
        annotationBoxPlotRect = plotRect;
        annotationBoxStart = event->pos();
        annotationBoxCurrent = event->pos();
        annotationBoxActive = true;
        viewport()->setCursor(Qt::CrossCursor);
        viewport()->update();
        return true;
    }
    return false;
}

void PlotView::updateAnnotationBox(QMouseEvent *event)
{
    const QRect bounds = visiblePlotRect(annotationBoxPlotRect);
    annotationBoxCurrent = QPoint(clamp(event->pos().x(), bounds.left(), bounds.right()),
                                  clamp(event->pos().y(), bounds.top(), bounds.bottom()));
    viewport()->update();
}

void PlotView::finishAnnotationBox(QMouseEvent *event)
{
    updateAnnotationBox(event);
    annotationBoxActive = false;
    viewport()->setCursor(Qt::OpenHandCursor);
    viewport()->update();

    const QRect box = QRect(annotationBoxStart, annotationBoxCurrent).normalized();
    if (std::abs(annotationBoxCurrent.x() - annotationBoxStart.x()) < 4
        && std::abs(annotationBoxCurrent.y() - annotationBoxStart.y()) < 4)
        return;
    if (!mainSampleSource || annotationBoxChannel < 0
        || annotationBoxChannel >= static_cast<int>(spectrogramPlots.size()))
        return;

    const size_t count = mainSampleSource->count();
    const int scroll = horizontalScrollBar()->value();
    const size_t sampleStart = std::min(columnToSample(scroll + box.left()), count);
    const size_t sampleEnd = std::min(columnToSample(scroll + box.right() + 1), count);
    if (sampleEnd <= sampleStart)
        return;
    const SpectrogramPlot *spectrogram = spectrogramPlots[annotationBoxChannel];
    const int plotTop = annotationBoxPlotRect.top();
    const double upperHz = spectrogram->recordedFrequencyAtPixel(box.top() - plotTop, sampleStart);
    const double lowerHz = spectrogram->recordedFrequencyAtPixel(box.bottom() - plotTop, sampleStart);
    emit annotationDrawn(annotationBoxChannel, sampleStart, sampleEnd, lowerHz, upperHz);
}

void PlotView::paintAnnotationBox(QPainter &painter)
{
    if (!annotationBoxActive)
        return;
    painter.save();
    painter.setClipRect(visiblePlotRect(annotationBoxPlotRect));
    const QRect box = QRect(annotationBoxStart, annotationBoxCurrent).normalized();
    painter.fillRect(box, QColor(255, 255, 255, 40));
    painter.setPen(QPen(Qt::white, 1, Qt::DashLine));
    painter.drawRect(box);
    painter.restore();
}

PlotView::AnnotationEdgeHit PlotView::annotationEdgeAt(const QPoint &position) const
{
    AnnotationEdgeHit hit;
    if (position.y() < timeRulerHeight())
        return hit;
    const auto positioned = positionedPlots();
    for (auto placement = positioned.rbegin(); placement != positioned.rend(); ++placement) {
        if (!placement->primary)
            continue;
        const QRect plotRect(0, plotViewportY(placement->y),
                             viewport()->width(), placement->plot->height());
        if (!plotRect.contains(position))
            continue;
        const auto *spectrogram = static_cast<const SpectrogramPlot *>(placement->plot);
        QRect box;
        hit.edges = spectrogram->manualAnnotationEdgesAt(
            position - QPoint(0, plotRect.top()), hit.annotationIndex, box);
        if (hit.edges == 0)
            return hit;
        hit.channel = static_cast<int>(
            std::find(spectrogramPlots.begin(), spectrogramPlots.end(), spectrogram)
            - spectrogramPlots.begin());
        hit.left = box.x();
        hit.right = box.x() + box.width();
        hit.top = plotRect.top() + box.y();
        hit.bottom = plotRect.top() + box.y() + box.height();
        hit.plotRect = plotRect;
        return hit;
    }
    return hit;
}

static Qt::CursorShape annotationEdgeCursor(int edges)
{
    if (edges == SpectrogramPlot::WholeBox)
        return Qt::SizeAllCursor;
    const bool horizontal = edges & (SpectrogramPlot::LeftEdge | SpectrogramPlot::RightEdge);
    const bool vertical = edges & (SpectrogramPlot::TopEdge | SpectrogramPlot::BottomEdge);
    if (horizontal && vertical) {
        const bool mainDiagonal = ((edges & SpectrogramPlot::LeftEdge) != 0)
            == ((edges & SpectrogramPlot::TopEdge) != 0);
        return mainDiagonal ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor;
    }
    return horizontal ? Qt::SizeHorCursor : Qt::SizeVerCursor;
}

void PlotView::updateAnnotationEdgeCursor(const QPoint &position)
{
    const AnnotationEdgeHit hit = annotationEdgeAt(position);
    if (hit.edges != 0) {
        viewport()->setCursor(annotationEdgeCursor(hit.edges));
        annotationEdgeCursorShown = true;
    } else if (annotationEdgeCursorShown) {
        viewport()->setCursor(Qt::OpenHandCursor);
        annotationEdgeCursorShown = false;
    }
}

QRect PlotView::visiblePlotRect(const QRect &plotRect) const
{
    const int rulerHeight = timeRulerHeight();
    return plotRect.intersected(QRect(0, rulerHeight, viewport()->width(),
                                      viewport()->height() - rulerHeight));
}

int PlotView::primaryChannelAt(const QPoint &position, QRect &plotRect) const
{
    if (position.y() < timeRulerHeight())
        return -1;
    const auto positioned = positionedPlots();
    for (auto placement = positioned.rbegin(); placement != positioned.rend(); ++placement) {
        if (!placement->primary)
            continue;
        const QRect rect(0, plotViewportY(placement->y),
                         viewport()->width(), placement->plot->height());
        if (!rect.contains(position))
            continue;
        plotRect = rect;
        return static_cast<int>(
            std::find(spectrogramPlots.begin(), spectrogramPlots.end(), placement->plot)
            - spectrogramPlots.begin());
    }
    return -1;
}

void PlotView::updateAnnotationMoveTarget(const QPoint &position)
{
    // Overlaid channels share one rect, so staying over the box's own plot keeps its channel.
    if (visiblePlotRect(annotationResize.plotRect).contains(position)) {
        annotationMoveChannel = annotationResize.channel;
        annotationMovePlotRect = annotationResize.plotRect;
        return;
    }
    QRect plotRect;
    const int channel = primaryChannelAt(position, plotRect);
    if (channel >= 0) {
        annotationMoveChannel = channel;
        annotationMovePlotRect = plotRect;
    }
}

const QRect &PlotView::annotationResizeBounds() const
{
    return annotationResize.edges == SpectrogramPlot::WholeBox
        ? annotationMovePlotRect : annotationResize.plotRect;
}

QRect PlotView::annotationResizeRect() const
{
    const QRect bounds = visiblePlotRect(annotationResizeBounds());
    const int x = clamp(annotationResizeCurrent.x(), 0, viewport()->width());
    const int y = clamp(annotationResizeCurrent.y(), bounds.top(), bounds.bottom());
    const int edges = annotationResize.edges;
    if (edges == SpectrogramPlot::WholeBox) {
        const QPoint shift(x - annotationResizeStart.x(), y - annotationResizeStart.y());
        return QRect(QPoint(annotationResize.left, annotationResize.top),
                     QPoint(annotationResize.right, annotationResize.bottom)).translated(shift);
    }
    const int left = edges & SpectrogramPlot::LeftEdge ? x : annotationResize.left;
    const int right = edges & SpectrogramPlot::RightEdge ? x : annotationResize.right;
    const int top = edges & SpectrogramPlot::TopEdge ? y : annotationResize.top;
    const int bottom = edges & SpectrogramPlot::BottomEdge ? y : annotationResize.bottom;
    return QRect(QPoint(std::min(left, right), std::min(top, bottom)),
                 QPoint(std::max(left, right), std::max(top, bottom)));
}

void PlotView::finishAnnotationResize(QMouseEvent *event)
{
    annotationResizeCurrent = event->pos();
    annotationResizeActive = false;
    viewport()->update();
    if (annotationResize.channel < 0
        || annotationResize.channel >= static_cast<int>(spectrogramPlots.size()))
        return;
    SpectrogramPlot *spectrogram = spectrogramPlots[annotationResize.channel];
    const int plotTop = annotationResize.plotRect.top();
    if ((annotationResizeCurrent - annotationResizeStart).manhattanLength() < 4) {
        // A click, not a drag: select the annotation as a click always has.
        QMouseEvent press(QEvent::MouseButtonPress,
                          QPointF(annotationResizeStart - QPoint(0, plotTop)),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        spectrogram->mouseEvent(QEvent::MouseButtonPress, &press);
        return;
    }
    const auto &annotations = spectrogram->input()->annotationList;
    if (annotationResize.annotationIndex >= static_cast<int>(annotations.size()))
        return;
    const Annotation &annotation = annotations[annotationResize.annotationIndex];

    // Edges that were not dragged keep their exact values rather than a pixel's
    // worth; dragging an edge past the opposite one turns the box inside out.
    const int edges = annotationResize.edges;
    quint64 start = annotation.sampleRange.minimum;
    quint64 end = annotation.sampleRange.maximum;
    double lowerHz = annotation.frequencyRange.minimum;
    double upperHz = annotation.frequencyRange.maximum;
    if (edges == SpectrogramPlot::WholeBox) {
        const quint64 duration = end - start;
        const qint64 shift = static_cast<qint64>(
            annotationResizeCurrent.x() - annotationResizeStart.x())
            * static_cast<qint64>(samplesPerColumn());
        qint64 moved = std::max<qint64>(0, static_cast<qint64>(start) + shift);
        if (mainSampleSource && mainSampleSource->count() >= duration)
            moved = std::min<qint64>(moved, mainSampleSource->count() - duration);
        start = static_cast<quint64>(moved);
        end = start + duration;
        if (annotationMoveChannel < 0
            || annotationMoveChannel >= static_cast<int>(spectrogramPlots.size()))
            return;
        const auto rowFrequency = [&](const SpectrogramPlot *plot, const QRect &plotRect, int y) {
            const QRect bounds = visiblePlotRect(plotRect);
            return plot->recordedFrequencyAtPixel(
                clamp(y, bounds.top(), bounds.bottom()) - plotRect.top(),
                static_cast<size_t>(annotation.sampleRange.minimum));
        };
        const double frequencyShift =
            rowFrequency(spectrogramPlots[annotationMoveChannel], annotationMovePlotRect,
                         annotationResizeCurrent.y())
            - rowFrequency(spectrogram, annotationResize.plotRect, annotationResizeStart.y());
        lowerHz += frequencyShift;
        upperHz += frequencyShift;
    }
    if (edges & (SpectrogramPlot::LeftEdge | SpectrogramPlot::RightEdge)) {
        const int x = clamp(annotationResizeCurrent.x(), 0, viewport()->width());
        const quint64 dragged = columnToSample(horizontalScrollBar()->value() + x);
        const quint64 fixed = (edges & SpectrogramPlot::LeftEdge) ? end : start;
        start = std::min(dragged, fixed);
        end = std::max(dragged, fixed);
    }
    if (edges & (SpectrogramPlot::TopEdge | SpectrogramPlot::BottomEdge)) {
        const QRect bounds = visiblePlotRect(annotationResize.plotRect);
        const int y = clamp(annotationResizeCurrent.y(), bounds.top(), bounds.bottom());
        const double dragged = spectrogram->recordedFrequencyAtPixel(
            y - plotTop, static_cast<size_t>(start));
        const double fixed = (edges & SpectrogramPlot::TopEdge) ? lowerHz : upperHz;
        lowerHz = std::min(dragged, fixed);
        upperHz = std::max(dragged, fixed);
    }
    if (mainSampleSource)
        end = std::min<quint64>(end, mainSampleSource->count());
    if (end <= start)
        end = start + 1;
    if (edges == SpectrogramPlot::WholeBox && annotationMoveChannel != annotationResize.channel) {
        emit annotationMovedToChannel(annotationResize.channel, annotationResize.annotationIndex,
                                      annotationMoveChannel, start, end, lowerHz, upperHz);
        return;
    }
    emit annotationExtentChanged(annotationResize.channel, annotationResize.annotationIndex,
                           start, end, lowerHz, upperHz);
}

void PlotView::paintAnnotationResize(QPainter &painter)
{
    if (!annotationResizeActive)
        return;
    painter.save();
    painter.setClipRect(visiblePlotRect(annotationResizeBounds()));
    painter.setPen(QPen(Qt::white, 1, Qt::DashLine));
    painter.drawRect(annotationResizeRect());
    painter.restore();
}

bool PlotView::isOverPrimarySpectrogram(int viewportY) const
{
    Plot *plot = plotAt(viewportY);
    return plot != nullptr && isPrimaryPlot(plot);
}

int PlotView::channelHeaderAt(const QPoint &pos) const
{
    if (channelLayout.mode() != CollectionChannelLayout::Mode::Stacked
        || channelLayout.visibleCount() < 2 || pos.y() < timeRulerHeight())
        return -1;
    const QFontMetrics metrics(viewport()->font());
    for (const auto &placement : positionedPlots()) {
        if (!placement.primary)
            continue;
        const auto *spectrogram = static_cast<const SpectrogramPlot *>(placement.plot);
        const QRect plotRect(0, plotViewportY(placement.y),
                             viewport()->width(), placement.plot->height());
        if (spectrogram->channelLabelRect(plotRect, metrics).contains(pos)) {
            const auto found = std::find(spectrogramPlots.begin(),
                                         spectrogramPlots.end(), spectrogram);
            return static_cast<int>(found - spectrogramPlots.begin());
        }
    }
    return -1;
}

// Returns the channel to insert before, or the channel count for the bottom.
int PlotView::channelDropTargetAt(int viewportY, int *indicatorY) const
{
    int lastBottom = timeRulerHeight();
    for (const auto &placement : positionedPlots()) {
        if (!placement.primary)
            continue;
        const int top = plotViewportY(placement.y);
        const int height = placement.plot->height();
        if (viewportY < top + height / 2) {
            *indicatorY = top;
            const auto found = std::find(spectrogramPlots.begin(),
                                         spectrogramPlots.end(), placement.plot);
            return static_cast<int>(found - spectrogramPlots.begin());
        }
        lastBottom = top + height;
    }
    *indicatorY = lastBottom;
    return static_cast<int>(spectrogramPlots.size());
}

bool PlotView::handleChannelDrag(QEvent::Type type, QMouseEvent *event)
{
    if (type == QEvent::MouseButtonPress) {
        if (event->button() != Qt::LeftButton)
            return false;
        const int channel = channelHeaderAt(event->pos());
        if (channel < 0)
            return false;
        draggedChannel = channel;
        channelDragY = event->pos().y();
        channelDropBefore = channelDropTargetAt(channelDragY, &channelDropIndicatorY);
        channelDragScrollTimer.start();
        viewport()->setCursor(Qt::SizeVerCursor);
        viewport()->update();
        return true;
    }

    if (type == QEvent::MouseMove) {
        if (draggedChannel >= 0) {
            channelDragY = event->pos().y();
            channelDropBefore = channelDropTargetAt(channelDragY, &channelDropIndicatorY);
            viewport()->update();
            return true;
        }
        const bool overHeader = event->buttons() == Qt::NoButton
            && channelHeaderAt(event->pos()) >= 0;
        if (overHeader != channelHeaderHovered) {
            channelHeaderHovered = overHeader;
            // QGraphicsView's hand-drag mode shows the open hand everywhere else.
            viewport()->setCursor(overHeader ? Qt::SizeVerCursor : Qt::OpenHandCursor);
        }
        return false;
    }

    if (type == QEvent::MouseButtonRelease && draggedChannel >= 0
        && event->button() == Qt::LeftButton) {
        const int channel = draggedChannel;
        const int before = channelDropTargetAt(event->pos().y(),
                                               &channelDropIndicatorY);
        draggedChannel = -1;
        channelDropBefore = -1;
        channelHeaderHovered = false;
        channelDragScrollTimer.stop();
        viewport()->setCursor(Qt::OpenHandCursor);
        channelLayout.moveChannelBefore(channel, before);
        updateView();
        QList<int> order;
        for (std::size_t index : channelLayout.displayOrder())
            order.append(static_cast<int>(index));
        emit collectionChannelOrderChanged(order);
        return true;
    }
    return false;
}

// Rows are often taller than the window, so scroll while the pointer is near an edge.
void PlotView::autoScrollChannelDrag()
{
    if (draggedChannel < 0) {
        channelDragScrollTimer.stop();
        return;
    }
    const int margin = 40;
    const int top = timeRulerHeight() + margin;
    const int bottom = viewport()->height() - margin;
    int step = 0;
    if (channelDragY < top)
        step = -(std::min(2 * margin, top - channelDragY) / 2 + 1);
    else if (channelDragY > bottom)
        step = std::min(2 * margin, channelDragY - bottom) / 2 + 1;
    if (step == 0)
        return;
    verticalScrollBar()->setValue(verticalScrollBar()->value() + step);
    channelDropBefore = channelDropTargetAt(channelDragY, &channelDropIndicatorY);
    viewport()->update();
}

void PlotView::setCollectionChannelOrder(const QList<int> &order)
{
    std::vector<std::size_t> displayOrder;
    for (int channel : order) {
        if (channel < 0)
            return;
        displayOrder.push_back(static_cast<std::size_t>(channel));
    }
    if (displayOrder == channelLayout.displayOrder()
        || !channelLayout.setDisplayOrder(displayOrder))
        return;
    updateView();
}

int PlotView::minimumTimeZoomExponent() const
{
    if (!mainSampleSource)
        return 0;
    return SpectrogramDecimation::minimumZoomExponentForFit(
        fftSize, std::max(1, viewport()->width()), mainSampleSource->count());
}

int PlotView::wholeFileTimeDecimation() const
{
    if (!mainSampleSource)
        return 1;
    return SpectrogramDecimation::fitTimeDecimation(
        fftSize, std::max(1, viewport()->width()), mainSampleSource->count());
}

void PlotView::updateTimeZoomRange()
{
    emit minimumTimeZoomExponentChanged(
        minimumTimeZoomExponent(), wholeFileTimeDecimation());
}

void PlotView::fitWholeFile()
{
    clearSelectedAnnotation();
    if (!mainSampleSource || mainSampleSource->count() == 0)
        return;
    const int exponent = minimumTimeZoomExponent();
    emit minimumTimeZoomExponentChanged(exponent, wholeFileTimeDecimation());
    emit timeZoomExponentRequested(exponent);
    horizontalScrollBar()->setValue(0);
    updateView();
}

void PlotView::paintDominantOverlay(
    QPainter &painter, const std::vector<PositionedPlot> &positioned,
    bool tintByChannel)
{
    std::vector<const PositionedPlot *> channels;
    for (const auto &placement : positioned) {
        if (placement.primary)
            channels.push_back(&placement);
    }
    if (channels.empty())
        return;

    const auto *first = channels.front();
    const QRect plotRect(0, plotViewportY(first->y),
                         viewport()->width(), first->plot->height());
    const QRect plotViewport(0, timeRulerHeight(), viewport()->width(),
                             std::max(0, viewport()->height() - timeRulerHeight()));
    const QRect visibleRect = plotRect.intersected(plotViewport);
    if (visibleRect.isEmpty())
        return;

    std::vector<QImage> layers;
    std::vector<QRgb> colors;
    layers.reserve(channels.size());
    colors.reserve(channels.size());
    for (const auto *placement : channels) {
        QImage layer(visibleRect.size(), QImage::Format_RGB32);
        layer.fill(Qt::black);
        QPainter layerPainter(&layer);
        layerPainter.translate(-visibleRect.topLeft());
        QRect channelRect(0, plotViewportY(placement->y),
                          viewport()->width(), placement->plot->height());
        placement->plot->paintMid(layerPainter, channelRect, viewRange);
        layerPainter.end();
        layers.push_back(std::move(layer));

        const auto *spectrogram = static_cast<const SpectrogramPlot *>(placement->plot);
        colors.push_back(spectrogram->colorTintValue().rgb());
    }

    QImage composite(visibleRect.size(), QImage::Format_RGB32);
    std::vector<const QRgb *> inputs(layers.size());
    for (int y = 0; y < composite.height(); ++y) {
        auto output = reinterpret_cast<QRgb *>(composite.scanLine(y));
        for (std::size_t channel = 0; channel < layers.size(); ++channel) {
            inputs[channel] = reinterpret_cast<const QRgb *>(
                layers[channel].constScanLine(y));
        }

        for (int x = 0; x < composite.width(); ++x) {
            int strongest = 0;
            int secondStrongest = 0;
            std::size_t strongestChannel = 0;
            for (std::size_t channel = 0; channel < inputs.size(); ++channel) {
                const QRgb pixel = inputs[channel][x];
                const int strength = std::max({qRed(pixel), qGreen(pixel), qBlue(pixel)});
                if (strength > strongest) {
                    secondStrongest = strongest;
                    strongest = strength;
                    strongestChannel = channel;
                } else if (strength > secondStrongest) {
                    secondStrongest = strength;
                }
            }

            if (strongest == 0) {
                output[x] = qRgb(0, 0, 0);
                continue;
            }

            // Brightness falls steadily with power in the spectrogram
            // colormap, so the brightest pixel is the strongest channel.
            if (!tintByChannel) {
                output[x] = inputs[strongestChannel][x];
                continue;
            }

            // A clear winner receives its full channel hue. Similar strengths
            // reduce saturation toward gray/white to make a tie obvious.
            const int advantage = strongest - secondStrongest;
            const QRgb base = colors[strongestChannel];
            const auto component = [secondStrongest, advantage](int baseComponent) {
                return secondStrongest + advantage * baseComponent / 255;
            };
            output[x] = qRgb(component(qRed(base)),
                             component(qGreen(base)),
                             component(qBlue(base)));
        }
    }
    painter.drawImage(visibleRect.topLeft(), composite);
}

void PlotView::contextMenuEvent(QContextMenuEvent * event)
{
    QMenu menu;

    // Get selected plot
    Plot *selectedPlot = plotAt(event->pos().y());
    if (selectedPlot == nullptr)
        return;
    auto it = std::find_if(plots.begin(), plots.end(),
        [selectedPlot](const std::unique_ptr<Plot> &plot) {
            return plot.get() == selectedPlot;
        });

    if (dynamic_cast<SpectrogramPlot *>(selectedPlot)
        && isPrimaryPlot(selectedPlot)) {
        auto *spectrogram = static_cast<SpectrogramPlot *>(selectedPlot);
        const int channel = static_cast<int>(
            std::find(spectrogramPlots.begin(), spectrogramPlots.end(), spectrogram)
            - spectrogramPlots.begin());
        int plotY = 0;
        for (const auto &placement : positionedPlots()) {
            if (placement.plot == selectedPlot)
                plotY = plotViewportY(placement.y);
        }
        const int annotationIndex = spectrogram->isAnnotationsEnabled()
            ? spectrogram->annotationAt(QPoint(event->pos().x(), event->pos().y() - plotY))
            : -1;
        const auto &annotations = spectrogram->input()->annotationList;
        if (annotationIndex >= 0 && annotationIndex < static_cast<int>(annotations.size())
            && annotations[annotationIndex].manualId >= 0) {
            QAction *edit = menu.addAction(tr("Edit annotation…"));
            connect(edit, &QAction::triggered, this, [this, channel, annotationIndex]() {
                emit annotationEditRequested(channel, annotationIndex);
            });
            QAction *remove = menu.addAction(tr("Delete annotation"));
            connect(remove, &QAction::triggered, this, [this, channel, annotationIndex]() {
                emit annotationDeleteRequested(channel, annotationIndex);
            });
            menu.addSeparator();
        }
        QAction *addFile = menu.addAction(tr("Add file…"));
        connect(addFile, &QAction::triggered,
                this, &PlotView::addFileRequested);
        menu.addSeparator();
    }

    // Add actions to add derived plots
    // that are compatible with selectedPlot's output
    QMenu *plotsMenu = menu.addMenu("Add derived plot");
    auto src = selectedPlot->output();
    auto compatiblePlots = as_range(Plots::plots.equal_range(src->sampleType()));
    for (auto p : compatiblePlots) {
        auto plotInfo = p.second;
        auto action = new QAction(QString("Add %1").arg(plotInfo.name), plotsMenu);
        auto plotCreator = plotInfo.creator;
        connect(
            action, &QAction::triggered,
            this, [=]() {
                addPlot(plotCreator(src));
            }
        );
        plotsMenu->addAction(action);
    }

    // Add submenu for extracting symbols
    QMenu *extractMenu = menu.addMenu("Extract symbols");
    // Add action to extract symbols from selected plot to stdout
    auto extract = new QAction("To stdout", extractMenu);
    connect(
        extract, &QAction::triggered,
        this, [=]() {
            extractSymbols(src, false);
        }
    );
    extract->setEnabled(cursorsEnabled && (src->sampleType() == typeid(float)));
    extractMenu->addAction(extract);

    // Add action to extract symbols from selected plot to clipboard
    auto extractClipboard = new QAction("Copy to clipboard", extractMenu);
    connect(
        extractClipboard, &QAction::triggered,
        this, [=]() {
            extractSymbols(src, true);
        }
    );
    extractClipboard->setEnabled(cursorsEnabled && (src->sampleType() == typeid(float)));
    extractMenu->addAction(extractClipboard);

    // Add action to export the selected samples into a file
    auto save = new QAction("Export samples to file...", &menu);
    connect(
        save, &QAction::triggered,
        this, [=]() {
            auto selectedSpectrogram = dynamic_cast<SpectrogramPlot *>(selectedPlot);
            if (selectedSpectrogram && isPrimaryPlot(selectedSpectrogram)) {
                exportSamples(selectedSpectrogram->tunerEnabled()
                    ? selectedSpectrogram->output() : selectedSpectrogram->input());
            } else {
                exportSamples(src);
            }
        }
    );
    menu.addAction(save);

    // Add action to remove the selected plot
    auto rem = new QAction("Remove plot", &menu);
    connect(
        rem, &QAction::triggered,
        this, [=]() {
            plots.erase(it);
        }
    );
    // Collection channel spectrograms are authoritative and cannot be removed.
    rem->setEnabled(!isPrimaryPlot(selectedPlot));
    menu.addAction(rem);

    updateViewRange(false);
    if(menu.exec(event->globalPos()))
        updateView(false);
}

void PlotView::cursorsMoved()
{
    selectedSamples = {
        columnToSample(horizontalScrollBar()->value() + cursors.selection().minimum),
        columnToSample(horizontalScrollBar()->value() + cursors.selection().maximum)
    };

    emitTimeSelection();
    viewport()->update();
}

void PlotView::emitTimeSelection()
{
    size_t sampleCount = selectedSamples.length();
    float selectionTime = sampleRate > 0 ? sampleCount / (float)sampleRate : 0;
    emit timeSelectionChanged(selectionTime);
}

void PlotView::enableCursors(bool enabled)
{
    cursorsEnabled = enabled;
    if (enabled) {
        int margin = viewport()->rect().width() / 3;
        cursors.setSelection({viewport()->rect().left() + margin, viewport()->rect().right() - margin});
        cursorsMoved();
    }
    viewport()->update();
}

bool PlotView::viewportEvent(QEvent *event) {
    // Calculate the hover readout before any plot, cursor, or zoom handler can
    // consume the move.  Previously those early returns prevented both time
    // and frequency from updating even though the pointer was over a valid
    // spectrogram.
    if (event->type() == QEvent::MouseMove)
        updateHoverPosition(static_cast<QMouseEvent *>(event));

    if (event->type() == QEvent::MouseButtonDblClick) {
        auto mouseEvent = static_cast<QMouseEvent *>(event);
        if (mouseEvent->button() == Qt::LeftButton
            && isOverPrimarySpectrogram(mouseEvent->pos().y())) {
            fitWholeFile();
            return true;
        }
    }

    // Handle wheel events for zooming (before the parent's handler to stop normal scrolling)
    if (event->type() == QEvent::Wheel) {
        QWheelEvent *wheelEvent = (QWheelEvent*)event;
        if (QApplication::keyboardModifiers() & Qt::ControlModifier) {
            bool canZoomIn = timeDecimation > 1 || zoomLevel < fftSize;
            bool canZoomOut = zoomLevel > 1
                || (mainSampleSource
                    && columnToSample(std::max(1, viewport()->width()))
                        < mainSampleSource->count());
            int delta = wheelEvent->angleDelta().y();
            if ((delta > 0 && canZoomIn) || (delta < 0 && canZoomOut)) {
                scrollZoomStepsAccumulated += delta;

                // `updateViewRange()` keeps the center sample in the same place after zoom. Apply
                // a scroll adjustment to keep the sample under the mouse cursor in the same place instead.
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
                zoomPos = wheelEvent->position().x();
#else
                zoomPos = wheelEvent->pos().x();
#endif
                zoomSample = columnToSample(horizontalScrollBar()->value() + zoomPos);
                if (scrollZoomStepsAccumulated >= 120) {
                    scrollZoomStepsAccumulated -= 120;
                    emit zoomIn();
                } else if (scrollZoomStepsAccumulated <= -120) {
                    scrollZoomStepsAccumulated += 120;
                    emit zoomOut();
                }
            }
            return true;
        }
    }

    // Pass mouse events to individual plot objects
    if (event->type() == QEvent::MouseButtonPress ||
        event->type() == QEvent::MouseMove ||
        event->type() == QEvent::MouseButtonRelease) {

        QMouseEvent *mouseEvent = static_cast<QMouseEvent *>(event);

        if (event->type() == QEvent::MouseButtonPress && playheadFollowing
            && mouseEvent->button() == Qt::LeftButton
            && mouseEvent->modifiers() == Qt::NoModifier
            && mainSampleSource && mainSampleSource->count() > 0
            && isOverPrimarySpectrogram(mouseEvent->pos().y())) {
            playheadClickPending = false;
            emit playheadRequested(sampleAtViewportX(mouseEvent->pos().x()));
            return true;
        }
        // A click that barely moves sets the playhead; a longer drag still pans.
        if (playheadClickPending
            && (mouseEvent->pos() - playheadClickStart).manhattanLength() > 4)
            playheadClickPending = false;
        if (event->type() == QEvent::MouseButtonRelease && playheadClickPending
            && mouseEvent->button() == Qt::LeftButton) {
            playheadClickPending = false;
            if (mainSampleSource && mainSampleSource->count() > 0)
                emit playheadRequested(sampleAtViewportX(mouseEvent->pos().x()));
        }

        if (event->type() == QEvent::MouseButtonPress
            && beginZoomWindow(mouseEvent))
            return true;
        if (zoomWindowActive && event->type() == QEvent::MouseMove) {
            updateZoomWindow(mouseEvent);
            return true;
        }
        if (zoomWindowActive && event->type() == QEvent::MouseButtonRelease
            && mouseEvent->button() == Qt::LeftButton) {
            finishZoomWindow(mouseEvent);
            return true;
        }
        if (event->type() == QEvent::MouseButtonPress
            && beginAnnotationBox(mouseEvent))
            return true;
        if (annotationBoxActive && event->type() == QEvent::MouseMove) {
            updateAnnotationBox(mouseEvent);
            return true;
        }
        if (annotationBoxActive && event->type() == QEvent::MouseButtonRelease
            && mouseEvent->button() == Qt::LeftButton) {
            finishAnnotationBox(mouseEvent);
            return true;
        }
        if (event->type() == QEvent::MouseButtonPress
            && mouseEvent->button() == Qt::LeftButton
            && mouseEvent->modifiers() == Qt::NoModifier) {
            const AnnotationEdgeHit hit = annotationEdgeAt(mouseEvent->pos());
            if (hit.edges != 0) {
                annotationResize = hit;
                annotationResizeStart = mouseEvent->pos();
                annotationResizeCurrent = mouseEvent->pos();
                annotationMoveChannel = hit.channel;
                annotationMovePlotRect = hit.plotRect;
                annotationResizeActive = true;
                viewport()->setCursor(annotationEdgeCursor(hit.edges));
                return true;
            }
        }
        if (annotationResizeActive && event->type() == QEvent::MouseMove) {
            annotationResizeCurrent = mouseEvent->pos();
            if (annotationResize.edges == SpectrogramPlot::WholeBox)
                updateAnnotationMoveTarget(annotationResizeCurrent);
            viewport()->update();
            return true;
        }
        if (annotationResizeActive && event->type() == QEvent::MouseButtonRelease
            && mouseEvent->button() == Qt::LeftButton) {
            finishAnnotationResize(mouseEvent);
            updateAnnotationEdgeCursor(mouseEvent->pos());
            return true;
        }
        if (handleChannelDrag(event->type(), mouseEvent))
            return true;
        if (event->type() == QEvent::MouseMove && mouseEvent->buttons() == Qt::NoButton)
            updateAnnotationEdgeCursor(mouseEvent->pos());

        if (mouseEvent->pos().y() >= timeRulerHeight()) {
            const auto positioned = positionedPlots();
            for (auto placement = positioned.rbegin(); placement != positioned.rend(); ++placement) {
                const int plotY = plotViewportY(placement->y);
                auto mouse_event = QMouseEvent(
                    event->type(),
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                    QPoint(mouseEvent->position().x(), mouseEvent->position().y() - plotY),
#else
                    QPoint(mouseEvent->pos().x(), mouseEvent->pos().y() - plotY),
#endif
                    mouseEvent->button(),
                    mouseEvent->buttons(),
                    QApplication::keyboardModifiers()
                );
                bool result = placement->plot->mouseEvent(
                    event->type(),
                    &mouse_event
                );
                if (result)
                    return true;
            }
        }

        if (cursorsEnabled)
            if (cursors.mouseEvent(event->type(), mouseEvent))
                return true;
    }

    if (event->type() == QEvent::Leave) {
        clearHoverPosition();
        for (auto&& plot : plots) {
            plot->leaveEvent();
        }

        if (cursorsEnabled)
            cursors.leaveEvent();
    }

    // Only a press nothing above claimed (annotation, cursor, zoom, channel
    // drag) can become a playhead click.
    if (event->type() == QEvent::MouseButtonPress) {
        auto mouseEvent = static_cast<QMouseEvent *>(event);
        playheadClickPending = mouseEvent->button() == Qt::LeftButton
            && mouseEvent->modifiers() == Qt::NoModifier
            && isOverPrimarySpectrogram(mouseEvent->pos().y());
        playheadClickStart = mouseEvent->pos();
    }

    // Handle parent eveents
    return QGraphicsView::viewportEvent(event);
}

void PlotView::extractSymbols(std::shared_ptr<AbstractSampleSource> src,
                              bool toClipboard)
{
    if (!cursorsEnabled)
        return;
    auto floatSrc = std::dynamic_pointer_cast<SampleSource<float>>(src);
    if (!floatSrc)
        return;
    auto samples = floatSrc->getSamples(selectedSamples.minimum, selectedSamples.length());
    auto step = (float)selectedSamples.length() / cursors.segments();
    auto symbols = std::vector<float>();
    for (auto i = step / 2; i < selectedSamples.length(); i += step)
    {
        symbols.push_back(samples[i]);
    }
    if (!toClipboard) {
        for (auto f : symbols)
            std::cout << f << ", ";
        std::cout << std::endl << std::flush;
    } else {
        QClipboard *clipboard = QGuiApplication::clipboard();
        QString symbolText;
        QTextStream symbolStream(&symbolText);
        for (auto f : symbols)
            symbolStream << f << ", ";
        clipboard->setText(symbolText);
    }
}

void PlotView::exportSamples(std::shared_ptr<AbstractSampleSource> src)
{
    if (src->sampleType() == typeid(std::complex<float>)) {
        exportSamples<std::complex<float>>(src);
    } else {
        exportSamples<float>(src);
    }
}

template<typename SOURCETYPE>
void PlotView::exportSamples(std::shared_ptr<AbstractSampleSource> src)
{
    auto sampleSrc = std::dynamic_pointer_cast<SampleSource<SOURCETYPE>>(src);
    if (!sampleSrc) {
        return;
    }

    QFileDialog dialog(this);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setNameFilter(getFileNameFilter<SOURCETYPE>());
    dialog.setOption(QFileDialog::DontUseNativeDialog, true);

    QGroupBox groupBox("Selection To Export", &dialog);
    QVBoxLayout vbox(&groupBox);

    QRadioButton cursorSelection("Cursor Selection", &groupBox);
    QRadioButton currentView("Current View", &groupBox);
    QRadioButton completeFile("Complete File (Experimental)", &groupBox);

    if (cursorsEnabled) {
        cursorSelection.setChecked(true);
    } else {
        currentView.setChecked(true);
        cursorSelection.setEnabled(false);
    }

    vbox.addWidget(&cursorSelection);
    vbox.addWidget(&currentView);
    vbox.addWidget(&completeFile);
    vbox.addStretch(1);

    groupBox.setLayout(&vbox);

    QGridLayout *l = dialog.findChild<QGridLayout*>();
    l->addWidget(&groupBox, 4, 1);

    QGroupBox groupBox2("Decimation");
    QSpinBox decimation(&groupBox2);
    decimation.setMinimum(1);
    decimation.setValue(1 / sampleSrc->relativeBandwidth());

    QVBoxLayout vbox2;
    vbox2.addWidget(&decimation);

    groupBox2.setLayout(&vbox2);
    l->addWidget(&groupBox2, 4, 2);

    if (dialog.exec()) {
        QStringList fileNames = dialog.selectedFiles();

        size_t start, end;
        if (cursorSelection.isChecked()) {
            start = selectedSamples.minimum;
            end = start + selectedSamples.length();
        } else if(currentView.isChecked()) {
            start = viewRange.minimum;
            end = start + viewRange.length();
        } else {
            start = 0;
            end = sampleSrc->count();
        }

        std::ofstream os (fileNames[0].toStdString(), std::ios::binary);

        size_t index;
        // viewRange.length() is used as some less arbitrary step value
        size_t step = viewRange.length();

        QProgressDialog progress("Exporting samples...", "Cancel", start, end, this);
        progress.setWindowModality(Qt::WindowModal);
        for (index = start; index < end; index += step) {
            progress.setValue(index);
            if (progress.wasCanceled())
                break;

            size_t length = std::min(step, end - index);
            auto samples = sampleSrc->getSamples(index, length);
            if (samples != nullptr) {
                for (auto i = 0; i < length; i += decimation.value()) {
                    os.write((const char*)&samples[i], sizeof(SOURCETYPE));
                }
            }
        }
    }
}

void PlotView::invalidateEvent()
{
    if (!mainSampleSource)
        return;
    horizontalScrollBar()->setMinimum(0);
    horizontalScrollBar()->setMaximum(sampleToColumn(mainSampleSource->count()));
    updateTimeZoomRange();
}

void PlotView::repaint()
{
    viewport()->update();
}

void PlotView::setCursorSegments(int segments)
{
    // Calculate number of samples per segment
    float sampPerSeg = (float)selectedSamples.length() / cursors.segments();

    // Alter selection to keep samples per segment the same
    selectedSamples.maximum = selectedSamples.minimum + (segments * sampPerSeg + 0.5f);

    cursors.setSegments(segments);
    updateView();
    emitTimeSelection();
}

void PlotView::setFFTAndZoom(int size, int zoom, int decimation)
{
    auto oldSamplesPerColumn = samplesPerColumn();

    // Set new FFT size
    fftSize = size;
    for (auto spectrogram : spectrogramPlots)
        spectrogram->setFFTSize(size);

    // Set new zoom level
    zoomLevel = zoom;
    timeDecimation = std::max(1, decimation);
    for (auto spectrogram : spectrogramPlots)
    {
        spectrogram->setZoomLevel(zoomLevel);
        spectrogram->setTimeDecimation(timeDecimation);
    }

    // Update horizontal (time) scrollbar
    horizontalScrollBar()->setSingleStep(10);
    horizontalScrollBar()->setPageStep(100);

    updateView(true, samplesPerColumn() < oldSamplesPerColumn);
    updateTimeZoomRange();
}

void PlotView::setPowerMin(int power)
{
    powerMin = power;
    for (auto spectrogram : spectrogramPlots)
        spectrogram->setPowerMin(power);
    updateView();
}

void PlotView::setPowerMax(int power)
{
    powerMax = power;
    for (auto spectrogram : spectrogramPlots)
        spectrogram->setPowerMax(power);
    updateView();
}

void PlotView::paintEvent(QPaintEvent *event)
{
    if (mainSampleSource == nullptr) return;

    QRect rect = QRect(0, 0, width(), height());
    QPainter painter(viewport());
    painter.fillRect(rect, Qt::black);


    const auto positioned = positionedPlots();
    painter.save();
    painter.setClipRect(QRect(0, timeRulerHeight(), width(),
                              std::max(0, height() - timeRulerHeight())));
    for (const auto &placement : positioned) {
        QRect plotRect(0, plotViewportY(placement.y),
                       width(), placement.plot->height());
        placement.plot->paintBack(painter, plotRect, viewRange);
    }

    const bool overlay = channelLayout.mode() == CollectionChannelLayout::Mode::Overlay;
    const auto visibleChannels = channelLayout.visibleCount();
    const bool rgbMix = overlay && collectionOverlayColorized
        && collectionOverlayColorMode == CollectionOverlayColorMode::RgbMix;
    // Every other overlay shows the strongest channel at each pixel. Averaging
    // the channels would dim frequencies only some channels cover, such as
    // the edges of a fixed RF span over differently tuned channels.
    const bool dominantOverlay = overlay && !rgbMix;
    if (dominantOverlay)
        paintDominantOverlay(painter, positioned, collectionOverlayColorized);
    for (const auto &placement : positioned) {
        if (dominantOverlay && placement.primary)
            continue;
        QRect plotRect(0, plotViewportY(placement.y),
                       width(), placement.plot->height());
        if (rgbMix && placement.primary && visibleChannels > 0) {
            painter.save();
            painter.setCompositionMode(QPainter::CompositionMode_Screen);
            placement.plot->paintMid(painter, plotRect, viewRange);
            painter.restore();
        } else {
            placement.plot->paintMid(painter, plotRect, viewRange);
        }
    }

    for (const auto &placement : positioned) {
        QRect plotRect(0, plotViewportY(placement.y),
                       width(), placement.plot->height());
        placement.plot->paintFront(painter, plotRect, viewRange);
    }

    // In the stacked layout, draw a line above every channel but the first so
    // it is obvious where one channel ends and the next begins.
    if (channelLayout.mode() == CollectionChannelLayout::Mode::Stacked
        && visibleChannels > 1) {
        bool firstChannel = true;
        for (const auto &placement : positioned) {
            if (!placement.primary)
                continue;
            if (!firstChannel)
                painter.fillRect(QRect(0, plotViewportY(placement.y) - 1, width(), 3),
                                 Qt::white);
            firstChannel = false;
        }
    }

    if (draggedChannel >= 0 && channelDropBefore >= 0) {
        const QColor dropColor(255, 200, 0);
        for (const auto &placement : positioned) {
            if (placement.plot == spectrogramPlots[draggedChannel]) {
                painter.setPen(QPen(dropColor, 2, Qt::DashLine));
                painter.drawRect(QRect(1, plotViewportY(placement.y) + 1,
                                       width() - 3, placement.plot->height() - 3));
            }
        }
        painter.fillRect(QRect(0, channelDropIndicatorY - 2, width(), 4), dropColor);
    }
    paintCrosshair(painter, positioned);
    painter.restore();
    if (cursorsEnabled)
        cursors.paintFront(painter, rect, viewRange);

    if (timeScaleEnabled) {
        paintTimeScale(painter, rect, viewRange);
    }

    if (timeDecimation > 1) {
        painter.save();
        const bool populating = std::any_of(
            spectrogramPlots.begin(), spectrogramPlots.end(),
            [](const SpectrogramPlot *plot) { return plot->isPopulatingAsyncTiles(); });
        const QString label = QString("TIME 1:%1  MAX HOLD%2")
            .arg(timeDecimation)
            .arg(populating ? "  ·  POPULATING" : "");
        QFont font = painter.font();
        font.setBold(true);
        painter.setFont(font);
        QFontMetrics metrics(font);
        QRect badge(0, 5, metrics.horizontalAdvance(label) + 16, metrics.height() + 10);
        badge.moveRight(viewport()->width() - 5);
        painter.fillRect(badge, QColor(0, 0, 0, 210));
        painter.setPen(QColor(255, 176, 0));
        painter.drawRect(badge);
        painter.drawText(badge.adjusted(8, 5, -8, -5),
                         Qt::AlignCenter, label);
        painter.restore();
    }

    paintPlayhead(painter);
    paintZoomWindow(painter);
    paintAnnotationBox(painter);
    paintAnnotationResize(painter);

}

void PlotView::paintPlayhead(QPainter &painter)
{
    if (!playheadVisible || !mainSampleSource)
        return;
    const int x = sampleToColumn(playheadSample) - horizontalScrollBar()->value();
    if (x < 0 || x >= viewport()->width())
        return;
    const int bottom = std::min(viewport()->height(),
                                plotViewportY(plotsHeight()));
    painter.save();
    painter.fillRect(QRect(x - 1, 0, 3, bottom), QColor(0, 0, 0, 160));
    painter.fillRect(QRect(x, 0, 1, bottom), Qt::white);
    const QPoint marker[] = {QPoint(x - 6, 0), QPoint(x + 6, 0), QPoint(x, 8)};
    painter.setPen(Qt::black);
    painter.setBrush(Qt::white);
    painter.drawPolygon(marker, 3);
    painter.restore();
}

quint64 PlotView::sampleAtViewportX(int x)
{
    const size_t sample = viewRange.minimum + static_cast<size_t>(std::max(0, x)) * samplesPerColumn()
        + samplesPerColumn() / 2;
    return static_cast<quint64>(std::min(sample, mainSampleSource->count() - 1));
}

void PlotView::setPlayhead(quint64 sample, bool following)
{
    playheadSample = static_cast<size_t>(sample);
    playheadFollowing = following;
    if (following && mainSampleSource) {
        const int column = sampleToColumn(playheadSample);
        const int left = horizontalScrollBar()->value();
        const int width = viewport()->width();
        // Turn the page before the playhead reaches the right edge, leaving a
        // little of what just played visible on the left.
        if (column < left || column >= left + width - width / 20) {
            horizontalScrollBar()->setValue(column - width / 10);
            updateView();
            return;
        }
    }
    if (playheadVisible)
        viewport()->update();
}

void PlotView::setPlayheadVisible(bool visible)
{
    playheadVisible = visible;
    viewport()->update();
}

void PlotView::paintTimeScale(QPainter &painter, QRect &rect, range_t<size_t> sampleRange)
{
    float startTime = (float)sampleRange.minimum / sampleRate;
    float stopTime = (float)sampleRange.maximum / sampleRate;
    float duration = stopTime - startTime;

    if (duration <= 0)
        return;

    painter.save();

    QPen pen(Qt::white, 1, Qt::SolidLine);
    painter.setPen(pen);
    QFontMetrics fm(painter.font());

    int tickWidth = 80;
    int maxTicks = rect.width() / tickWidth;

    double durationPerTick = 10 * pow(10, floor(log(duration / maxTicks) / log(10)));

    double firstTick = int(startTime / durationPerTick) * durationPerTick;

    double tick = firstTick;

    while (tick <= stopTime) {

        size_t tickSample = tick * sampleRate;
        int tickLine = sampleToColumn(tickSample - sampleRange.minimum);

        char buf[128];
        snprintf(buf, sizeof(buf), "%.06f", tick);
        painter.drawLine(tickLine, 0, tickLine, 30);
        painter.drawText(tickLine + 2, 25, buf);

        tick += durationPerTick;
    }

    // Draw small ticks
    durationPerTick /= 10;
    firstTick = int(startTime / durationPerTick) * durationPerTick;
    tick = firstTick;
    while (tick <= stopTime) {

        size_t tickSample = tick * sampleRate;
        int tickLine = sampleToColumn(tickSample - sampleRange.minimum);

        painter.drawLine(tickLine, 0, tickLine, 10);
        tick += durationPerTick;
    }

    painter.restore();
}

int PlotView::plotsHeight()
{
    int height = 0;
    for (const auto &placement : positionedPlots())
        height = std::max(height, placement.y + placement.plot->height());
    return height;
}

void PlotView::setCollectionChannelVisible(int channel, bool visible)
{
    if (channel < 0 || !channelLayout.setVisible(channel, visible))
        return;
    updateChannelLabelRows();
    updateView();
}

void PlotView::setCollectionChannelsOverlaid(bool overlay)
{
    channelLayout.setMode(overlay ? CollectionChannelLayout::Mode::Overlay
                                  : CollectionChannelLayout::Mode::Stacked);
    updateChannelLabelRows();
    updateChannelColorTints();
    updateView();
}

void PlotView::setCollectionOverlayColorized(bool colorized)
{
    collectionOverlayColorized = colorized;
    updateChannelColorTints();
    updateView();
}

void PlotView::setCollectionOverlayColorMode(int mode)
{
    if (mode < static_cast<int>(CollectionOverlayColorMode::DominantChannel)
        || mode > static_cast<int>(CollectionOverlayColorMode::BlendedHues))
        return;
    collectionOverlayColorMode = static_cast<CollectionOverlayColorMode>(mode);
    updateChannelColorTints();
    updateView();
}

void PlotView::centerOnAnnotation(quint64 sample, int channel,
                                  double frequencyOffsetHz)
{
    clearSelectedAnnotation();
    if (!mainSampleSource || mainSampleSource->count() == 0)
        return;

    const quint64 boundedSample = std::min<quint64>(
        sample, static_cast<quint64>(mainSampleSource->count() - 1));
    const size_t targetSample = static_cast<size_t>(boundedSample);
    if (channel >= 0 && channel < static_cast<int>(spectrogramPlots.size()))
        spectrogramPlots[channel]->setSelectedAnnotation(
            targetSample, frequencyOffsetHz);
    horizontalScrollBar()->setValue(
        sampleToColumn(targetSample) - viewport()->width() / 2);

    if (channel >= 0 && channel < static_cast<int>(spectrogramPlots.size())
        && channelLayout.isVisible(channel)) {
        const auto positioned = positionedPlots();
        const auto targetPlot = spectrogramPlots[channel];
        const auto placement = std::find_if(
            positioned.begin(), positioned.end(),
            [targetPlot](const PositionedPlot &item) {
                return item.plot == targetPlot;
            });
        if (placement != positioned.end()) {
            const int plotHeight = placement->plot->height();
            const double relativeY = sampleRate > 0.0
                ? 0.5 - frequencyOffsetHz / sampleRate : 0.5;
            const int frequencyY = clamp(
                static_cast<int>(relativeY * plotHeight), 0,
                std::max(0, plotHeight - 1));
            const int availableHeight = std::max(
                0, viewport()->height() - timeRulerHeight());
            verticalScrollBar()->setValue(
                placement->y + frequencyY - availableHeight / 2);
        }
    }
    updateView();
}

void PlotView::clearSelectedAnnotation()
{
    for (auto spectrogram : spectrogramPlots)
        spectrogram->clearSelectedAnnotation();
}

void PlotView::centerOnTime(quint64 sample)
{
    clearSelectedAnnotation();
    if (!mainSampleSource || mainSampleSource->count() == 0)
        return;

    const quint64 boundedSample = std::min<quint64>(
        sample, static_cast<quint64>(mainSampleSource->count() - 1));
    horizontalScrollBar()->setValue(
        sampleToColumn(static_cast<size_t>(boundedSample)) - viewport()->width() / 2);
    updateView();
}

void PlotView::zoomToTimeRange(quint64 sampleStart, quint64 sampleEnd, int anchor)
{
    clearSelectedAnnotation();
    if (!mainSampleSource || mainSampleSource->count() == 0)
        return;
    const quint64 start = std::min(sampleStart, sampleEnd);
    const quint64 end = std::max(sampleStart, sampleEnd);
    const quint64 span = std::max<quint64>(1, end - start);
    const int exponent = SpectrogramDecimation::closestZoomExponent(
        fftSize, std::max(1, viewport()->width()), static_cast<size_t>(span));
    emit timeZoomExponentRequested(exponent);

    const quint64 lastSample = static_cast<quint64>(mainSampleSource->count() - 1);
    if (anchor == 1) {
        // The right edge was dragged, so retain the original left edge.
        horizontalScrollBar()->setValue(
            sampleToColumn(static_cast<size_t>(std::min(start, lastSample))));
        updateView();
    } else if (anchor == 2) {
        // The left edge was dragged, so retain the original right edge.
        horizontalScrollBar()->setValue(
            sampleToColumn(static_cast<size_t>(std::min(end, lastSample))) - width());
        updateView();
    } else {
        centerOnTime(start + span / 2);
    }
}

void PlotView::moveTimeRangeTo(quint64 sampleStart, quint64)
{
    clearSelectedAnnotation();
    if (!mainSampleSource || mainSampleSource->count() == 0)
        return;
    const quint64 lastSample = static_cast<quint64>(mainSampleSource->count() - 1);
    horizontalScrollBar()->setValue(
        sampleToColumn(static_cast<size_t>(std::min(sampleStart, lastSample))));
    updateView();
}

void PlotView::resizeEvent(QResizeEvent * event)
{
    updateView();
    updateTimeZoomRange();
}

size_t PlotView::samplesPerColumn()
{
    return static_cast<size_t>(fftSize / zoomLevel) * timeDecimation;
}

void PlotView::scrollContentsBy(int dx, int dy)
{
    updateView();
}

void PlotView::showEvent(QShowEvent *event)
{
    // Intentionally left blank. See #171
}

void PlotView::updateViewRange(bool reCenter)
{
    if (!mainSampleSource)
        return;
    // Update current view
    auto start = columnToSample(horizontalScrollBar()->value());
    viewRange = {start, std::min(start + columnToSample(width()), mainSampleSource->count())};

    // Adjust time offset to zoom around central sample
    if (reCenter) {
        horizontalScrollBar()->setValue(
            sampleToColumn(zoomSample) - zoomPos
        );
    }
    zoomSample = viewRange.minimum + viewRange.length() / 2;
    zoomPos = width() / 2;
}

void PlotView::updateView(bool reCenter, bool expanding)
{
    if (!mainSampleSource) {
        viewport()->update();
        return;
    }
    if (!expanding) {
        updateViewRange(reCenter);
    }
    horizontalScrollBar()->setMaximum(std::max(0, sampleToColumn(mainSampleSource->count()) - width()));
    const int availablePlotHeight = std::max(
        0, viewport()->height() - timeRulerHeight());
    verticalScrollBar()->setMaximum(
        std::max(0, plotsHeight() - availablePlotHeight));
    if (expanding) {
        updateViewRange(reCenter);
    }

    // Update cursors
    range_t<int> newSelection = {
        sampleToColumn(selectedSamples.minimum) - horizontalScrollBar()->value(),
        sampleToColumn(selectedSamples.maximum) - horizontalScrollBar()->value()
    };
    cursors.setSelection(newSelection);

    // Re-paint
    viewport()->update();
    emit visibleTimeRangeChanged(
        static_cast<quint64>(viewRange.minimum),
        static_cast<quint64>(viewRange.maximum));
}

void PlotView::setSampleRate(double rate)
{
    sampleRate = rate;

    for (auto spectrogram : spectrogramPlots)
        spectrogram->setSampleRate(rate);

    updateFixedFrequencyView();

    emitTimeSelection();
}

void PlotView::enableScales(bool enabled)
{
    timeScaleEnabled = enabled;

    for (auto spectrogram : spectrogramPlots)
        spectrogram->enableScales(enabled);

    updateView();
}

void PlotView::enableAbsoluteFrequencyScale(bool enabled)
{
    absoluteFrequencyScaleEnabled = enabled;
    for (auto spectrogram : spectrogramPlots)
        spectrogram->enableAbsoluteFrequencyScale(enabled);
    viewport()->update();
}

void PlotView::enableFixedFrequencyView(bool enabled)
{
    fixedFrequencyViewEnabled = enabled;
    updateFixedFrequencyView();
    clearHoverPosition();
    viewport()->update();
}

void PlotView::updateFixedFrequencyView()
{
    bool haveExtent = false;
    double minimumHz = 0.0;
    double maximumHz = 0.0;

    for (auto spectrogram : spectrogramPlots) {
        const auto source = spectrogram->input();
        double centerMinimum = 0.0;
        double centerMaximum = 0.0;
        const bool haveCenters = frequencyOverrideEnabled
            ? (centerMinimum = centerMaximum = frequencyOverrideHz, true)
            : source->centerFrequencyRange(centerMinimum, centerMaximum);
        if (!haveCenters)
            continue;

        const double rate = sampleRate > 0.0 ? sampleRate : source->rate();
        if (!(rate > 0.0))
            continue;
        const double lower = source->realSignal()
            ? centerMinimum : centerMinimum - rate / 2.0;
        const double upper = centerMaximum + rate / 2.0;
        if (!haveExtent) {
            minimumHz = lower;
            maximumHz = upper;
            haveExtent = true;
        } else {
            minimumHz = std::min(minimumHz, lower);
            maximumHz = std::max(maximumHz, upper);
        }
    }

    for (auto spectrogram : spectrogramPlots) {
        spectrogram->setFixedFrequencyView(
            fixedFrequencyViewEnabled && haveExtent,
            minimumHz, maximumHz);
    }
}

void PlotView::setFrequencyOverride(double frequencyHz, bool enabled)
{
    frequencyOverrideHz = frequencyHz;
    frequencyOverrideEnabled = enabled;
    for (auto spectrogram : spectrogramPlots)
        spectrogram->setFrequencyOverride(frequencyHz, enabled);
    updateFixedFrequencyView();
    clearHoverPosition();
    viewport()->update();
}

void PlotView::enableAnnotations(bool enabled)
{
    annotationsEnabled = enabled;
    for (auto spectrogram : spectrogramPlots)
        spectrogram->enableAnnotations(enabled);

    viewport()->update();
}

void PlotView::setAnnotationVisibilityFilter(
    bool enabled, const std::vector<QSet<int>> &visibleIndices)
{
    annotationVisibilityFilterEnabled = enabled;
    this->visibleAnnotationIndices = visibleIndices;
    for (std::size_t channel = 0; channel < spectrogramPlots.size(); ++channel) {
        spectrogramPlots[channel]->setAnnotationVisibilityFilter(
            enabled,
            channel < visibleIndices.size()
                ? visibleIndices[channel] : QSet<int>());
    }
    viewport()->update();
}

void PlotView::enableAnnotationCommentsTooltips(bool enabled)
{
    annotationCommentsEnabled = enabled;

    viewport()->update();
}

int PlotView::sampleToColumn(size_t sample)
{
    return sample / samplesPerColumn();
}

size_t PlotView::columnToSample(int col)
{
    return col * samplesPerColumn();
}

void PlotView::setCrosshair(int channel, quint64 sample, double frequencyOffsetHz, bool visible)
{
    crosshairChannel = visible ? channel : -1;
    crosshairSample = sample;
    crosshairOffsetHz = frequencyOffsetHz;
    viewport()->update();
}

void PlotView::paintCrosshair(QPainter &painter, const std::vector<PositionedPlot> &positioned)
{
    if (crosshairChannel < 0 || crosshairChannel >= static_cast<int>(spectrogramPlots.size())
        || crosshairSample < viewRange.minimum)
        return;
    const SpectrogramPlot *spectrogram = spectrogramPlots[crosshairChannel];
    for (const auto &placement : positioned) {
        if (!placement.primary || placement.plot != spectrogram)
            continue;
        const QRect plotRect(0, plotViewportY(placement.y), width(), placement.plot->height());
        const double column = std::floor(
            static_cast<double>(crosshairSample - viewRange.minimum) / samplesPerColumn());
        const double x = column + 0.5;
        const double y = plotRect.top() + spectrogram->pixelAtFrequencyOffset(
            crosshairOffsetHz, crosshairSample) + 0.5;
        painter.save();
        painter.setClipRect(plotRect, Qt::IntersectClip);
        // A dark edge keeps the line visible on the bright end of the colour map.
        for (const QPen &pen : {QPen(QColor(0, 0, 0, 160), 3.0), QPen(Qt::white, 1.0)}) {
            painter.setPen(pen);
            painter.drawLine(QPointF(x, plotRect.top()), QPointF(x, plotRect.bottom()));
            painter.drawLine(QPointF(plotRect.left(), y), QPointF(plotRect.right(), y));
        }
        painter.restore();
    }
}
