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

#pragma once

#include <QCache>
#include <QColor>
#include <QFontMetrics>
#include <QHash>
#include <QImage>
#include <QRect>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QWidget>
#include "fft.h"
#include "inputsource.h"
#include "plot.h"
#include "tuner.h"
#include "tunertransform.h"

#include <memory>
#include <array>
#include <math.h>
#include <vector>

class AnnotationLocation;
struct AsyncSpectrogramState;


class TileCacheKey
{

public:
    TileCacheKey(int fftSize, int zoomLevel, int timeDecimation, size_t sample) {
        this->fftSize = fftSize;
        this->zoomLevel = zoomLevel;
        this->timeDecimation = timeDecimation;
        this->sample = sample;
    }

    bool operator==(const TileCacheKey &k2) const {
        return (this->fftSize == k2.fftSize) &&
               (this->zoomLevel == k2.zoomLevel) &&
               (this->timeDecimation == k2.timeDecimation) &&
               (this->sample == k2.sample);
    }

    int fftSize;
    int zoomLevel;
    int timeDecimation;
    size_t sample;
};

class SpectrogramPlot : public Plot
{
    Q_OBJECT

public:
    SpectrogramPlot(std::shared_ptr<SampleSource<std::complex<float>>> src);
    ~SpectrogramPlot() override;
    void invalidateEvent() override;
    std::shared_ptr<AbstractSampleSource> output() override;
    void paintFront(QPainter &painter, QRect &rect, range_t<size_t> sampleRange) override;
    void paintMid(QPainter &painter, QRect &rect, range_t<size_t> sampleRange) override;
    bool mouseEvent(QEvent::Type type, QMouseEvent *event) override;
    void leaveEvent() override;
    std::shared_ptr<SampleSource<std::complex<float>>> input() { return inputSource; };
    QString utcTimeAt(size_t sample) const { return inputSource->utcTimeAt(sample); }
    void setSampleRate(double sampleRate);
    bool tunerEnabled();
    void enableScales(bool enabled);
    void enableAbsoluteFrequencyScale(bool enabled);
    void setFixedFrequencyView(bool enabled, double minimumHz,
                               double maximumHz);
    void setFrequencyOverride(double frequencyHz, bool enabled);
    void enableAnnotations(bool enabled);
    void setAnnotationVisibilityFilter(bool enabled,
                                       const QSet<int> &visibleIndices);
    bool isAnnotationsEnabled();
    void clearSelectedAnnotation();
    void setSelectedAnnotation(size_t sample, double frequencyOffsetHz);
    QString *mouseAnnotationComment(const QMouseEvent *event);
    void setChannelLabel(const QString &label) { channelLabel = label; }
    void setChannelLabelRow(int row) { channelLabelRow = row; }
    // Empty when the plot has no channel label.
    QRect channelLabelRect(const QRect &rect, const QFontMetrics &metrics) const;
    void setColorTint(const QColor &color);
    QColor colorTintValue() const { return colorTint; }
    double frequencyAtPixel(int y, size_t sample, bool absolute) const;
    // The row, possibly fractional or off the plot, that frequencyAtPixel maps to this offset.
    double pixelAtFrequencyOffset(double offsetHz, size_t sample) const;
    // The dB the pixel at row y of the column holding sample is coloured by; NaN off
    // the recorded band, or when a heavily decimated column would be too slow to compute.
    double powerAtPixel(int y, size_t sample);
    // In the recording's own frame, which the frequency override does not change.
    double recordedFrequencyAtPixel(int y, size_t sample) const {
        return frequencyAtPixel(y, sample, false) + inputSource->centerFrequencyAt(sample);
    }
    // The annotationList index of the annotation painted at this point, or -1.
    int annotationAt(const QPoint &position);
    enum AnnotationEdge { LeftEdge = 1, RightEdge = 2, TopEdge = 4, BottomEdge = 8,
                          WholeBox = 16 };
    // The AnnotationEdge flags of an inspectrum-mc annotation's box near position,
    // WholeBox inside it away from the edges, or 0. Sets that annotation's index
    // and its painted box, in plot coordinates.
    int manualAnnotationEdgesAt(const QPoint &position, int &annotationIndex,
                                QRect &box) const;
    bool isPopulatingAsyncTiles() const { return !pendingPixmapTiles.isEmpty(); }

public slots:
    void setFFTSize(int size);
    void setPowerMax(int power);
    void setPowerMin(int power);
    void setZoomLevel(int zoom);
    void setTimeDecimation(int decimation);
    void tunerMoved();

signals:
    void annotationActivated(int annotationIndex, quint64 sample,
                             double frequencyOffsetHz);

private:
    const int linesPerGraduation = 50;
    static const int tileSize = 65536; // This must be a multiple of the maximum FFT size

    std::shared_ptr<SampleSource<std::complex<float>>> inputSource;
    std::vector<AnnotationLocation> visibleAnnotationLocations;
    std::unique_ptr<FFT> fft;
    std::vector<float> window;
    QCache<TileCacheKey, QPixmap> pixmapCache;
    QCache<TileCacheKey, std::array<float, tileSize>> fftCache;
    uint colormap[256];
    QColor colorTint;
    QPixmap pendingPixmap;
    QSet<TileCacheKey> pendingPixmapTiles;
    QTimer asyncTileTimer;
    std::shared_ptr<AsyncSpectrogramState> asyncState;

    int fftSize;
    int zoomLevel;
    int timeDecimation = 1;
    float powerMax;
    float powerMin;
    double sampleRate;
    bool frequencyScaleEnabled;
    bool absoluteFrequencyScaleEnabled = false;
    bool fixedFrequencyViewEnabled = false;
    double fixedFrequencyMinimumHz = 0.0;
    double fixedFrequencyMaximumHz = 0.0;
    bool frequencyOverrideEnabled = false;
    double frequencyOverrideHz = 0.0;
    bool sigmfAnnotationsEnabled;
    bool annotationVisibilityFilterEnabled = false;
    QSet<int> visibleAnnotationIndices;
    bool selectedAnnotationEnabled = false;
    size_t selectedAnnotationSample = 0;
    double selectedAnnotationFrequencyOffsetHz = 0.0;
    QString channelLabel;
    int channelLabelRow = 0;

    Tuner tuner;
    std::shared_ptr<TunerTransform> tunerTransform;

    QPixmap* getPixmapTile(size_t tile);
    void scheduleAsyncPixmapTiles(const std::vector<size_t> &tiles);
    void consumeAsyncPixmapTiles();
    void invalidateAsyncTiles();
    float* getFFTTile(size_t tile);
    float* getFFTTile(size_t tile, int decimation);
    void getLine(float *dest, size_t sample);
    size_t getStride();
    int getFFTStride();
    float getTunerPhaseInc();
    std::vector<float> getTunerTaps();
    int linesPerTile();
    void updateColormap();
    void paintFrequencyScale(QPainter &painter, QRect &rect,
                             range_t<size_t> sampleRange);
    double centerFrequencyAt(size_t sample) const;
    // Cache the two different font measurements independently across page turns.
    QHash<QString, QPair<int, int>> annotationWidths;
    QFont annotationFont;
    struct AnnotationLayer;
    std::unique_ptr<AnnotationLayer> annotationLayer;
    void drawAnnotations(QPainter &painter, QRect &rect, range_t<size_t> sampleRange);
    void paintAnnotations(QPainter &painter, QRect &rect, range_t<size_t> sampleRange);
};

class AnnotationLocation
{
public:
    Annotation annotation;
    int annotationIndex;

    AnnotationLocation(Annotation annotation, int annotationIndex,
                       QRect markerBounds, QRect labelBounds)
        : annotation(annotation), annotationIndex(annotationIndex),
          markerBounds(markerBounds), labelBounds(labelBounds) {}

    bool isInside(int pos_x, int pos_y) {
        const QPoint position(pos_x, pos_y);
        return markerBounds.contains(position) || labelBounds.contains(position);
    }
    const QRect &bounds() const { return markerBounds; }

private:
    QRect markerBounds;
    QRect labelBounds;
};
