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

#pragma once

#include <QGraphicsView>
#include <QPaintEvent>
#include <QList>
#include <QSet>
#include <QTimer>

#include "collectionchannelcolor.h"
#include "cursors.h"
#include "collectionchannellayout.h"
#include "inputsource.h"
#include "plot.h"
#include "samplesource.h"
#include "spectrogramplot.h"
#include "traceplot.h"

struct PlotChannel
{
    std::shared_ptr<SampleSource<std::complex<float>>> source;
    QString label;
};

class PlotView : public QGraphicsView, Subscriber
{
    Q_OBJECT

public:
    PlotView(std::shared_ptr<SampleSource<std::complex<float>>> input);
    void setChannels(const std::vector<PlotChannel> &channels,
                     bool preserveLayout = false);
    void setSampleRate(double rate);
    void setAnnotationVisibilityFilter(
        bool enabled, const std::vector<QSet<int>> &visibleIndices);
    bool isCollectionChannelVisible(int channel) const {
        return channel >= 0 && channelLayout.isVisible(static_cast<std::size_t>(channel));
    }

signals:
    void timeSelectionChanged(float time);
    // Each channel's spectrogram tint; invalid where it uses the default colours.
    void channelColorTintsChanged(const QList<QColor> &tints);
    void zoomIn();
    void zoomOut();
    // powerDb is NaN when the power under the pointer is not known.
    void hoverPositionChanged(quint64 sample, double timeSeconds,
                              double frequencyHz, QString utcTime, bool valid,
                              double powerDb);
    // The spectrogram channel under the pointer, with the frequency as an offset from its centre.
    void channelHoverChanged(int channel, quint64 sample, double frequencyOffsetHz, bool valid);
    void visibleTimeRangeChanged(quint64 sampleStart, quint64 sampleEnd);
    void timeZoomExponentRequested(int exponent);
    void minimumTimeZoomExponentChanged(int exponent, int fitDecimation);
    void frequencyInformationChanged(bool available, double centerFrequencyHz,
                                     bool selectAbsoluteByDefault);
    void annotationActivated(quint64 sample, int channel,
                             double frequencyOffsetHz, int annotationIndex);
    void addFileRequested();
    // Channel indices from the top of the stacked layout to the bottom.
    void collectionChannelOrderChanged(const QList<int> &order);
    // A plain click on the spectrogram, at the clicked sample.
    void playheadRequested(quint64 sample);
    // A Shift+drag box on a channel's spectrogram. Frequencies are in the
    // channel's own frame (absolute where the recording gives a frequency).
    void annotationDrawn(int channel, quint64 sampleStart, quint64 sampleEnd,
                         double lowerHz, double upperHz);
    // Index into the channel source's annotationList of an annotation drawn in inspectrum-mc.
    void annotationEditRequested(int channel, int annotationIndex);
    void annotationDeleteRequested(int channel, int annotationIndex);
    // The new extent after an edge or corner drag; undragged edges keep their values.
    void annotationExtentChanged(int channel, int annotationIndex, quint64 sampleStart,
                           quint64 sampleEnd, double lowerHz, double upperHz);
    // A box dragged from inside and dropped on another channel; the extent is on the timeline.
    void annotationMovedToChannel(int fromChannel, int annotationIndex, int toChannel,
                                  quint64 sampleStart, quint64 sampleEnd,
                                  double lowerHz, double upperHz);

public slots:
    // While following (playing), the view scrolls to keep the playhead on screen, and a plain
    // press on the spectrogram pauses there before annotations or cursors can take it.
    void setPlayhead(quint64 sample, bool following);
    void setPlayheadVisible(bool visible);
    void cursorsMoved();
    void enableCursors(bool enabled);
    void enableScales(bool enabled);
    void enableAbsoluteFrequencyScale(bool enabled);
    void enableFixedFrequencyView(bool enabled);
    void setFrequencyOverride(double frequencyHz, bool enabled);
    void enableAnnotations(bool enabled);
    void enableAnnotationCommentsTooltips(bool enabled);
    void invalidateEvent() override;
    void repaint();
    void setCursorSegments(int segments);
    void setFFTAndZoom(int fftSize, int zoomLevel, int timeDecimation);
    void setPowerMin(int power);
    void setPowerMax(int power);
    void setCollectionChannelVisible(int channel, bool visible);
    // A crosshair on one channel, at a sample and a frequency offset from its centre.
    void setCrosshair(int channel, quint64 sample, double frequencyOffsetHz, bool visible);
    void setCollectionChannelOrder(const QList<int> &order);
    void setCollectionChannelsOverlaid(bool overlay);
    void setCollectionOverlayColorized(bool colorized);
    void setCollectionOverlayColorMode(int mode);
    void clearSelectedAnnotation();
    void centerOnAnnotation(quint64 sample, int channel,
                            double frequencyOffsetHz);
    void centerOnTime(quint64 sample);
    void zoomToTimeRange(quint64 sampleStart, quint64 sampleEnd, int anchor);
    void moveTimeRangeTo(quint64 sampleStart, quint64 sampleEnd);

protected:
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent * event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent * event) override;
    void scrollContentsBy(int dx, int dy) override;
    bool viewportEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    struct PositionedPlot {
        Plot *plot;
        int y;
        bool primary;
    };

    Cursors cursors;
    CollectionChannelLayout channelLayout;
    std::shared_ptr<SampleSource<std::complex<float>>> mainSampleSource;
    std::vector<SpectrogramPlot *> spectrogramPlots;
    std::vector<std::unique_ptr<Plot>> plots;
    range_t<size_t> viewRange;
    range_t<size_t> selectedSamples;
    int zoomPos;
    size_t zoomSample;

    int fftSize = 1024;
    int zoomLevel = 1;
    int timeDecimation = 1;
    int powerMin = -100;
    int powerMax = 0;
    bool cursorsEnabled = false;
    int crosshairChannel = -1;
    quint64 crosshairSample = 0;
    double crosshairOffsetHz = 0.0;
    double sampleRate = 0.0;
    bool timeScaleEnabled = true;
    bool absoluteFrequencyScaleEnabled = false;
    bool fixedFrequencyViewEnabled = false;
    bool frequencyOverrideEnabled = false;
    double frequencyOverrideHz = 0.0;
    bool annotationsEnabled = true;
    bool annotationVisibilityFilterEnabled = false;
    std::vector<QSet<int>> visibleAnnotationIndices;
    int scrollZoomStepsAccumulated = 0;
    bool annotationCommentsEnabled = true;
    bool collectionOverlayColorized = false;
    CollectionOverlayColorMode collectionOverlayColorMode =
        CollectionOverlayColorMode::DominantChannel;
    bool zoomWindowActive = false;
    QPoint zoomWindowStart;
    QPoint zoomWindowCurrent;
    int zoomWindowPlotTop = 0;
    int zoomWindowPlotHeight = 0;
    int draggedChannel = -1;
    int channelDropBefore = -1;
    int channelDropIndicatorY = 0;
    bool channelHeaderHovered = false;
    int channelDragY = 0;
    QTimer channelDragScrollTimer;
    bool playheadVisible = false;
    size_t playheadSample = 0;
    bool playheadClickPending = false;
    QPoint playheadClickStart;
    bool playheadFollowing = false;
    bool annotationBoxActive = false;
    int annotationBoxChannel = -1;
    // The whole plot, part of which may be scrolled out of the viewport.
    QRect annotationBoxPlotRect;
    QPoint annotationBoxStart;
    QPoint annotationBoxCurrent;
    struct AnnotationEdgeHit {
        int edges = 0;
        int channel = -1;
        int annotationIndex = -1;
        // Viewport coordinates; right and bottom are the painted edges themselves.
        int left = 0, right = 0, top = 0, bottom = 0;
        QRect plotRect;
    };
    bool annotationResizeActive = false;
    AnnotationEdgeHit annotationResize;
    QPoint annotationResizeStart;
    QPoint annotationResizeCurrent;
    // Where a whole-box move would land: the channel under the pointer, or the last one it was over.
    int annotationMoveChannel = -1;
    QRect annotationMovePlotRect;
    bool annotationEdgeCursorShown = false;

    void addPlot(Plot *plot);
    void emitTimeSelection();
    void extractSymbols(std::shared_ptr<AbstractSampleSource> src, bool toClipboard);
    void exportSamples(std::shared_ptr<AbstractSampleSource> src);
    template<typename SOURCETYPE> void exportSamples(std::shared_ptr<AbstractSampleSource> src);
    int plotsHeight();
    size_t samplesPerColumn();
    void updateViewRange(bool reCenter);
    void updateView(bool reCenter = false, bool expanding = false);
    void paintTimeScale(QPainter &painter, QRect &rect, range_t<size_t> sampleRange);
    void updateAnnotationTooltip(QMouseEvent *event);
    void updateHoverPosition(QMouseEvent *event);
    void clearHoverPosition();
    bool isPrimaryPlot(const Plot *plot) const;
    std::vector<PositionedPlot> positionedPlots() const;
    Plot *plotAt(int viewportY) const;
    void updateChannelLabelRows();
    void updateChannelColorTints();
    void updateFixedFrequencyView();
    // Overlay the channels by showing the strongest one at each pixel. With
    // tintByChannel the pixel takes that channel's tint; otherwise it keeps the
    // channel's own spectrogram colour.
    void paintCrosshair(QPainter &painter, const std::vector<PositionedPlot> &positioned);
    void paintDominantOverlay(QPainter &painter,
                              const std::vector<PositionedPlot> &positioned,
                              bool tintByChannel);
    void paintZoomWindow(QPainter &painter);
    void paintPlayhead(QPainter &painter);
    bool beginZoomWindow(QMouseEvent *event);
    void updateZoomWindow(QMouseEvent *event);
    void finishZoomWindow(QMouseEvent *event);
    bool beginAnnotationBox(QMouseEvent *event);
    void updateAnnotationBox(QMouseEvent *event);
    void finishAnnotationBox(QMouseEvent *event);
    void paintAnnotationBox(QPainter &painter);
    AnnotationEdgeHit annotationEdgeAt(const QPoint &position) const;
    // The part of a plot below the time ruler and inside the viewport.
    QRect visiblePlotRect(const QRect &plotRect) const;
    int primaryChannelAt(const QPoint &position, QRect &plotRect) const;
    void updateAnnotationMoveTarget(const QPoint &position);
    const QRect &annotationResizeBounds() const;
    void updateAnnotationEdgeCursor(const QPoint &position);
    void finishAnnotationResize(QMouseEvent *event);
    // The box being resized, with the dragged edges at the pointer.
    QRect annotationResizeRect() const;
    void paintAnnotationResize(QPainter &painter);
    bool isOverPrimarySpectrogram(int viewportY) const;
    // The sample under viewport column x, within a non-empty main source.
    quint64 sampleAtViewportX(int x);
    int channelHeaderAt(const QPoint &pos) const;
    int channelDropTargetAt(int viewportY, int *indicatorY) const;
    bool handleChannelDrag(QEvent::Type type, QMouseEvent *event);
    void autoScrollChannelDrag();
    int wholeFileTimeDecimation() const;
    int minimumTimeZoomExponent() const;
    void updateTimeZoomRange();
    void fitWholeFile();
    int timeRulerHeight() const;
    int plotViewportY(int contentY) const;

    int sampleToColumn(size_t sample);
    size_t columnToSample(int col);
};
