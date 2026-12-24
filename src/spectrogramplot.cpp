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

#include "spectrogramplot.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QPainter>
#include <QPaintEvent>
#include <QPixmapCache>
#include <QRect>
#include <QtConcurrent>
#include <liquid/liquid.h>
#include <algorithm>
#include <atomic>
#include <deque>
#include <functional>
#include <cstdlib>
#include <limits>
#include <mutex>
#include "spectrogramcolormap.h"
#include "spectrogramdecimation.h"
#include "spectrumline.h"
#include "util.h"

struct AsyncTileRequest
{
    TileCacheKey key;
    std::shared_ptr<SampleSource<std::complex<float>>> source;
    float powerMin;
    float powerMax;
    std::array<uint, 256> colormap;
    int lines;
    quint64 generation;
    bool fixedFrequencyView;
    double fixedFrequencyMinimumHz;
    double fixedFrequencyMaximumHz;
    double sampleRate;
    bool realSignal;
    bool frequencyOverrideEnabled;
    double frequencyOverrideHz;
    bool powersUseFixedRows;
};

struct AsyncTileResult
{
    TileCacheKey key;
    QImage image;
    quint64 generation;
    bool complete;
};

struct AsyncSpectrogramState
{
    std::mutex mutex;
    std::deque<AsyncTileRequest> requests;
    std::vector<AsyncTileResult> results;
    std::atomic<quint64> generation{0};
    std::atomic<bool> alive{true};
    bool workerRunning = false;
};

static bool asyncRequestIsCurrent(const std::shared_ptr<AsyncSpectrogramState> &state,
                                  quint64 generation)
{
    return state->alive.load() && state->generation.load() == generation;
}

static QImage renderTileImage(const float *powers,
                              const AsyncTileRequest &request)
{
    QImage image(request.lines, request.key.fftSize, QImage::Format_RGB32);
    const float powerRange = -1.0f / std::abs(int(request.powerMin - request.powerMax));
    if (request.fixedFrequencyView
        && request.fixedFrequencyMaximumHz > request.fixedFrequencyMinimumHz
        && request.sampleRate > 0.0) {
        image.fill(request.colormap[255]);
        const int displayHeight = request.realSignal
            ? request.key.fftSize / 2 : request.key.fftSize;
        const int firstBin = request.realSignal ? request.key.fftSize / 2 : 0;
        const double span = request.fixedFrequencyMaximumHz
            - request.fixedFrequencyMinimumHz;
        std::vector<float> remapped;
        const float *displayPowers = powers;
        if (!request.powersUseFixedRows) {
            remapped.assign(
                static_cast<size_t>(request.lines) * displayHeight,
                -std::numeric_limits<float>::infinity());
            const int baseStride = request.key.fftSize / request.key.zoomLevel;
            for (int x = 0; x < request.lines; ++x) {
                const size_t sample = request.key.sample
                    + static_cast<size_t>(x) * request.key.timeDecimation
                        * baseStride;
                const double center = request.frequencyOverrideEnabled
                    ? request.frequencyOverrideHz
                    : request.source->centerFrequencyAt(sample);
                for (int bin = firstBin; bin < request.key.fftSize; ++bin) {
                    const double offset =
                        (static_cast<double>(bin) + 0.5) / request.key.fftSize
                            * request.sampleRate - request.sampleRate / 2.0;
                    const double frequency = center + offset;
                    const int destinationY = static_cast<int>(std::floor(
                        (request.fixedFrequencyMaximumHz - frequency) / span
                            * displayHeight));
                    if (destinationY < 0 || destinationY >= displayHeight)
                        continue;
                    float &destination = remapped[
                        static_cast<size_t>(x) * displayHeight + destinationY];
                    destination = std::max(
                        destination, powers[x * request.key.fftSize + bin]);
                }
            }
            displayPowers = remapped.data();
        }
        for (int y = 0; y < displayHeight; ++y) {
            auto scanLine = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < request.lines; ++x) {
                const float value = request.powersUseFixedRows
                    ? displayPowers[x * request.key.fftSize + y]
                    : displayPowers[static_cast<size_t>(x) * displayHeight + y];
                const float normalized = clamp(
                    (value - request.powerMax) * powerRange, 0.0f, 1.0f);
                scanLine[x] = request.colormap[
                    static_cast<uint8_t>(normalized * 255)];
            }
        }
        return image;
    }

    for (int y = 0; y < request.key.fftSize; ++y) {
        auto scanLine = reinterpret_cast<QRgb *>(
            image.scanLine(request.key.fftSize - y - 1));
        for (int x = 0; x < request.lines; ++x) {
            const float value = powers[x * request.key.fftSize + y];
            const float normalized = clamp(
                (value - request.powerMax) * powerRange, 0.0f, 1.0f);
            scanLine[x] = request.colormap[
                static_cast<uint8_t>(normalized * 255)];
        }
    }
    return image;
}

static void runAsyncSpectrogramWorker(
    const std::shared_ptr<AsyncSpectrogramState> &state)
{
    std::unique_ptr<FFT> fft;
    std::vector<float> window;
    int preparedFFTSize = 0;

    while (state->alive.load()) {
        AsyncTileRequest request{
            {0, 0, 1, 0}, nullptr, 0, 0, {}, 0, 0,
            false, 0.0, 0.0, 0.0, false, false, 0.0, false};
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->requests.empty()) {
                state->workerRunning = false;
                return;
            }
            // New viewport batches are appended after older work. Each batch
            // is inserted in reverse so LIFO processing fills it left-to-right.
            request = std::move(state->requests.back());
            state->requests.pop_back();
        }
        if (!asyncRequestIsCurrent(state, request.generation))
            continue;

        if (preparedFFTSize != request.key.fftSize) {
            fft.reset(new FFT(request.key.fftSize, FFTW_ESTIMATE));
            preparedFFTSize = request.key.fftSize;
            window = hannWindow(preparedFFTSize);
        }

        std::vector<float> maxima(
            request.lines * request.key.fftSize,
            -std::numeric_limits<float>::infinity());
        std::vector<float> line(request.key.fftSize);
        const int baseStride = request.key.fftSize / request.key.zoomLevel;
        const int publishInterval = std::max(1, request.lines / 8);
        bool canceled = false;

        for (int x = 0; x < request.lines; ++x) {
            float *output = maxima.data() + x * request.key.fftSize;
            for (int bin = 0; bin < request.key.timeDecimation; ++bin) {
                if (!asyncRequestIsCurrent(state, request.generation)) {
                    canceled = true;
                    break;
                }
                const size_t sample = request.key.sample
                    + (static_cast<size_t>(x) * request.key.timeDecimation + bin)
                        * baseStride;
                computeSpectrumLine(*request.source, *fft, window.data(),
                                    request.key.fftSize, sample, line.data());
                if (request.fixedFrequencyView
                    && request.fixedFrequencyMaximumHz
                        > request.fixedFrequencyMinimumHz
                    && request.sampleRate > 0.0) {
                    request.powersUseFixedRows = true;
                    const int displayHeight = request.realSignal
                        ? request.key.fftSize / 2 : request.key.fftSize;
                    const int firstBin = request.realSignal
                        ? request.key.fftSize / 2 : 0;
                    const double span = request.fixedFrequencyMaximumHz
                        - request.fixedFrequencyMinimumHz;
                    const double center = request.frequencyOverrideEnabled
                        ? request.frequencyOverrideHz
                        : request.source->centerFrequencyAt(sample);
                    for (int frequencyBin = firstBin;
                         frequencyBin < request.key.fftSize; ++frequencyBin) {
                        const double offset =
                            (static_cast<double>(frequencyBin) + 0.5)
                                / request.key.fftSize * request.sampleRate
                            - request.sampleRate / 2.0;
                        const int destinationY = static_cast<int>(std::floor(
                            (request.fixedFrequencyMaximumHz
                             - (center + offset)) / span * displayHeight));
                        if (destinationY >= 0 && destinationY < displayHeight) {
                            output[destinationY] = std::max(
                                output[destinationY], line[frequencyBin]);
                        }
                    }
                } else {
                    for (int frequency = 0;
                         frequency < request.key.fftSize; ++frequency) {
                        output[frequency] = std::max(
                            output[frequency], line[frequency]);
                    }
                }
            }
            if (canceled)
                break;

            const bool complete = x + 1 == request.lines;
            if (complete || (x + 1) % publishInterval == 0) {
                auto image = renderTileImage(maxima.data(), request);
                std::lock_guard<std::mutex> lock(state->mutex);
                if (asyncRequestIsCurrent(state, request.generation)) {
                    state->results.push_back(
                        {request.key, std::move(image), request.generation, complete});
                }
            }
        }
    }

    std::lock_guard<std::mutex> lock(state->mutex);
    state->workerRunning = false;
}


// The playhead and crosshair advance independently of the annotations.
// Keep a single transparent layer and its matching hit targets per plot.
struct SpectrogramPlot::AnnotationLayer
{
    QImage pixels;
    QRect rect;
    QRect bounds;
    QFont font;
    size_t first, last, stride;
    double rate, low, high;
    bool fixed, selected, filtered;
    size_t selectedSample;
    double selectedOffset;
    QString channel;
    int row;
    QSet<int> indices;
    std::vector<Annotation> entries;

    bool matches(const std::vector<Annotation> &list) const
    {
        // Sources allow in-place edits, including edits that only affect a tooltip.
        return entries.size() == list.size()
            && std::equal(entries.begin(), entries.end(), list.begin(),
                          [](const Annotation &a, const Annotation &b) {
                return a.sampleRange.minimum == b.sampleRange.minimum
                    && a.sampleRange.maximum == b.sampleRange.maximum
                    && a.frequencyRange.minimum == b.frequencyRange.minimum
                    && a.frequencyRange.maximum == b.frequencyRange.maximum
                    && a.centerFrequency == b.centerFrequency && a.manualId == b.manualId
                    && a.label == b.label && a.comment == b.comment && a.event == b.event
                    && a.utcTime == b.utcTime && a.packetSample == b.packetSample
                    && a.packetUtcTime == b.packetUtcTime && a.color == b.color
                    && a.transmitterId == b.transmitterId;
            });
    }
};

SpectrogramPlot::SpectrogramPlot(std::shared_ptr<SampleSource<std::complex<float>>> src) : Plot(src), inputSource(src), fftSize(512), tuner(fftSize, this)
{
    asyncState = std::make_shared<AsyncSpectrogramState>();
    asyncTileTimer.setInterval(33);
    connect(&asyncTileTimer, &QTimer::timeout,
            this, &SpectrogramPlot::consumeAsyncPixmapTiles);
    setFFTSize(fftSize);
    zoomLevel = 1;
    powerMax = 0.0f;
    powerMin = -50.0f;
    sampleRate = 0;
    frequencyScaleEnabled = false;
    sigmfAnnotationsEnabled = true;

    updateColormap();

    tunerTransform = std::make_shared<TunerTransform>(src);
    connect(&tuner, &Tuner::tunerMoved, this, &SpectrogramPlot::tunerMoved);
}

SpectrogramPlot::~SpectrogramPlot()
{
    asyncState->alive.store(false);
    asyncState->generation.fetch_add(1);
    std::lock_guard<std::mutex> lock(asyncState->mutex);
    asyncState->requests.clear();
    asyncState->results.clear();
}

void SpectrogramPlot::setColorTint(const QColor &color)
{
    if (colorTint == color)
        return;
    colorTint = color;
    updateColormap();
    pixmapCache.clear();
    invalidateAsyncTiles();
    emit repaint();
}

double SpectrogramPlot::frequencyAtPixel(int y, size_t sample,
                                         bool absolute) const
{
    const double rate = sampleRate > 0.0 ? sampleRate : inputSource->rate();
    if (!(rate > 0.0) || height() <= 0)
        return absolute ? centerFrequencyAt(sample) : 0.0;

    const double position = clamp(
        (static_cast<double>(y) + 0.5) / height(), 0.0, 1.0);
    if (fixedFrequencyViewEnabled
        && fixedFrequencyMaximumHz > fixedFrequencyMinimumHz) {
        const double frequency = fixedFrequencyMaximumHz
            - position * (fixedFrequencyMaximumHz - fixedFrequencyMinimumHz);
        return absolute ? frequency : frequency - centerFrequencyAt(sample);
    }
    const double offset = inputSource->realSignal()
        ? (1.0 - position) * rate / 2.0
        : (0.5 - position) * rate;
    return absolute ? centerFrequencyAt(sample) + offset : offset;
}

double SpectrogramPlot::pixelAtFrequencyOffset(double offsetHz, size_t sample) const
{
    const double rate = sampleRate > 0.0 ? sampleRate : inputSource->rate();
    if (!(rate > 0.0) || height() <= 0)
        return -1.0;

    double position;
    if (fixedFrequencyViewEnabled
        && fixedFrequencyMaximumHz > fixedFrequencyMinimumHz) {
        const double frequency = offsetHz + centerFrequencyAt(sample);
        position = (fixedFrequencyMaximumHz - frequency)
            / (fixedFrequencyMaximumHz - fixedFrequencyMinimumHz);
    } else if (inputSource->realSignal()) {
        position = 1.0 - 2.0 * offsetHz / rate;
    } else {
        position = 0.5 - offsetHz / rate;
    }
    return position * height() - 0.5;
}

double SpectrogramPlot::powerAtPixel(int y, size_t sample)
{
    const double unknown = std::numeric_limits<double>::quiet_NaN();
    const double rate = sampleRate > 0.0 ? sampleRate : inputSource->rate();
    if (!fft || !(rate > 0.0) || y < 0 || y >= height()
        || timeDecimation > SpectrogramDecimation::asynchronousThreshold)
        return unknown;

    // A column max-holds timeDecimation FFT lines starting on a stride boundary.
    const size_t columnStart = sample - sample % getStride();
    const double offset = frequencyAtPixel(y, columnStart, false);
    const int bin = static_cast<int>(std::floor((offset / rate + 0.5) * fftSize));
    if (bin < 0 || bin >= fftSize)
        return unknown;
    std::vector<float> line(fftSize);
    float power = -std::numeric_limits<float>::infinity();
    for (int decimationBin = 0; decimationBin < timeDecimation; ++decimationBin) {
        getLine(line.data(), columnStart
                + static_cast<size_t>(decimationBin) * getFFTStride());
        power = std::max(power, line[bin]);
    }
    return power;
}

double SpectrogramPlot::centerFrequencyAt(size_t sample) const
{
    return frequencyOverrideEnabled
        ? frequencyOverrideHz : inputSource->centerFrequencyAt(sample);
}

void SpectrogramPlot::updateColormap()
{
    const std::array<QRgb, 256> shared = spectrogramColormap(colorTint);
    std::copy(shared.begin(), shared.end(), colormap);
}

void SpectrogramPlot::invalidateEvent()
{
    // HACK: this makes sure we update the height for real signals (as InputSource is passed here before the file is opened)
    setFFTSize(fftSize);

    pixmapCache.clear();
    fftCache.clear();
    invalidateAsyncTiles();
    emit repaint();
}

void SpectrogramPlot::paintFront(QPainter &painter, QRect &rect, range_t<size_t> sampleRange)
{
    if (tunerEnabled())
        tuner.paintFront(painter, rect, sampleRange);

    if (frequencyScaleEnabled)
        paintFrequencyScale(painter, rect, sampleRange);

    if (sigmfAnnotationsEnabled)
        paintAnnotations(painter, rect, sampleRange);

    if (!channelLabel.isEmpty()) {
        painter.save();
        const QRect header = channelLabelRect(rect, QFontMetrics(painter.font()));
        painter.fillRect(header, QColor(0, 0, 0, 180));
        painter.setPen(colorTint.isValid() ? colorTint : QColor(Qt::white));
        painter.drawText(header.adjusted(7, 4, -7, -4), Qt::AlignLeft | Qt::AlignVCenter,
                         channelLabel);
        painter.restore();
    }
}

QRect SpectrogramPlot::channelLabelRect(const QRect &rect,
                                        const QFontMetrics &metrics) const
{
    if (channelLabel.isEmpty())
        return QRect();
    const int headerY = rect.top() + 5 + channelLabelRow * (metrics.height() + 10);
    return QRect(rect.left() + 5, headerY,
                 metrics.horizontalAdvance(channelLabel) + 14, metrics.height() + 8);
}

void SpectrogramPlot::paintFrequencyScale(
    QPainter &painter, QRect &rect, range_t<size_t> sampleRange)
{
    if (!(sampleRate > 0.0)) {
        return;
    }

    if (sampleRate / 2 > UINT64_MAX) {
        return;
    }

    if (fixedFrequencyViewEnabled
        && fixedFrequencyMaximumHz > fixedFrequencyMinimumHz) {
        const double span = fixedFrequencyMaximumHz - fixedFrequencyMinimumHz;
        const double targetStep = span / std::max(1.0, rect.height() / 50.0);
        const double magnitude = std::pow(10.0, std::floor(std::log10(targetStep)));
        const double normalized = targetStep / magnitude;
        const double majorStep = (normalized <= 1.0 ? 1.0
                                  : normalized <= 2.0 ? 2.0
                                  : normalized <= 5.0 ? 5.0 : 10.0) * magnitude;
        const double scale = fixedFrequencyMaximumHz >= 1.0e9 ? 1.0e9
                           : fixedFrequencyMaximumHz >= 1.0e6 ? 1.0e6
                           : fixedFrequencyMaximumHz >= 1.0e3 ? 1.0e3 : 1.0;
        const QString suffix = scale == 1.0e9 ? QStringLiteral(" GHz")
                             : scale == 1.0e6 ? QStringLiteral(" MHz")
                             : scale == 1.0e3 ? QStringLiteral(" kHz")
                                             : QStringLiteral(" Hz");
        const int decimals = clamp(
            static_cast<int>(std::ceil(-std::log10(majorStep / scale))),
            0, 6);
        painter.save();
        painter.setPen(QPen(Qt::white, 1, Qt::SolidLine));
        const double firstTick = std::ceil(fixedFrequencyMinimumHz / majorStep)
            * majorStep;
        for (double frequency = firstTick;
             frequency <= fixedFrequencyMaximumHz + majorStep * 1.0e-9;
             frequency += majorStep) {
            const int tickY = rect.y() + static_cast<int>(std::lround(
                (fixedFrequencyMaximumHz - frequency) / span * rect.height()));
            painter.drawLine(0, tickY, 30, tickY);
            painter.drawText(
                5, tickY + 15,
                QString::number(frequency / scale, 'f', decimals) + suffix);
        }
        const double minorStep = majorStep / 10.0;
        const double firstMinor = std::ceil(fixedFrequencyMinimumHz / minorStep)
            * minorStep;
        for (double frequency = firstMinor;
             frequency <= fixedFrequencyMaximumHz + minorStep * 1.0e-9;
             frequency += minorStep) {
            const int tickY = rect.y() + static_cast<int>(std::lround(
                (fixedFrequencyMaximumHz - frequency) / span * rect.height()));
            painter.drawLine(0, tickY, 3, tickY);
        }
        painter.restore();
        return;
    }

    // At which pixel is F_+sampleRate/2
    int y = rect.y();

    int plotHeight = rect.height();
    if (inputSource->realSignal())
        plotHeight *= 2;

    double bwPerPixel = (double)sampleRate / plotHeight;
    int tickHeight = 50;

    uint64_t bwPerTick = 10 * pow(10, floor(log(bwPerPixel * tickHeight) / log(10)));

    if (bwPerTick < 1) {
        return;
    }

    painter.save();

    QPen pen(Qt::white, 1, Qt::SolidLine);
    painter.setPen(pen);
    uint64_t tick = 0;
    const bool absolute = absoluteFrequencyScaleEnabled
        && (frequencyOverrideEnabled || inputSource->hasFrequencyInformation());
    const double centerFrequency = centerFrequencyAt(sampleRange.minimum);
    const auto frequencyLabel = [bwPerTick](double frequency, bool relative) {
        const double magnitude = std::abs(frequency);
        double scale = 1.0;
        QString suffix = QStringLiteral("Hz");
        if (magnitude >= 1.0e9) {
            scale = 1.0e9;
            suffix = QStringLiteral("GHz");
        } else if (magnitude >= 1.0e6) {
            scale = 1.0e6;
            suffix = QStringLiteral("MHz");
        } else if (magnitude >= 1.0e3) {
            scale = 1.0e3;
            suffix = QStringLiteral("kHz");
        }
        const double scaledStep = static_cast<double>(bwPerTick) / scale;
        int decimals = clamp(
            static_cast<int>(std::ceil(-std::log10(scaledStep))), 0, 6);
        if (!relative && scale > 1.0)
            decimals = std::max(decimals, 3);
        const QString sign = relative && frequency > 0.0
            ? QStringLiteral("+") : QString();
        return sign + QString::number(frequency / scale, 'f', decimals)
            + QStringLiteral(" ") + suffix;
    };

    while (tick <= sampleRate / 2) {

        int tickpy = plotHeight / 2 - tick / bwPerPixel + y;
        int tickny = plotHeight / 2 + tick / bwPerPixel + y;

        if (!inputSource->realSignal())
            painter.drawLine(0, tickny, 30, tickny);
        painter.drawLine(0, tickpy, 30, tickpy);

        if (absolute || tick != 0) {
            if (!inputSource->realSignal() && tick != 0) {
                painter.drawText(
                    5, tickny - 5,
                    frequencyLabel(absolute ? centerFrequency - tick
                                            : -static_cast<double>(tick),
                                   !absolute));
            }
            const int positiveLabelY = inputSource->realSignal() && tick == 0
                ? tickpy - 5 : tickpy + 15;
            painter.drawText(
                5, positiveLabelY,
                frequencyLabel(absolute ? centerFrequency + tick
                                        : static_cast<double>(tick),
                               !absolute));
        }

        tick += bwPerTick;
    }

    // Draw small ticks
    bwPerTick /= 10;

    if (bwPerTick >= 1 ) {
        tick = 0;
        while (tick <= sampleRate / 2) {

            int tickpy = plotHeight / 2 - tick / bwPerPixel + y;
            int tickny = plotHeight / 2 + tick / bwPerPixel + y;

            if (!inputSource->realSignal())
                painter.drawLine(0, tickny, 3, tickny);
            painter.drawLine(0, tickpy, 3, tickpy);

            tick += bwPerTick;
        }
    }
    painter.restore();
}

void SpectrogramPlot::paintAnnotations(QPainter &painter, QRect &rect, range_t<size_t> sampleRange)
{
    const auto &entries = inputSource->annotationList;
    const auto *device = painter.device();
    const qreal ratio = device->devicePixelRatioF();
    const QRect bounds = rect.adjusted(-2, -2, 2, 2).intersected(painter.viewport());
    const double rate = sampleRate > 0 ? sampleRate : inputSource->rate();
    if (entries.empty() || bounds.isEmpty() || !(rate > 0)) {
        visibleAnnotationLocations.clear();
        annotationLayer.reset();
        return;
    }
    const auto *layer = annotationLayer.get();
    if (!layer || layer->rect != rect || layer->bounds != bounds
        || layer->pixels.devicePixelRatio() != ratio || layer->font != painter.font()
        || layer->first != sampleRange.minimum || layer->last != sampleRange.maximum
        || layer->stride != getStride() || layer->rate != rate
        || layer->fixed != fixedFrequencyViewEnabled || layer->low != fixedFrequencyMinimumHz
        || layer->high != fixedFrequencyMaximumHz || layer->channel != channelLabel
        || layer->row != channelLabelRow || layer->filtered != annotationVisibilityFilterEnabled
        || layer->indices != visibleAnnotationIndices || layer->selected != selectedAnnotationEnabled
        || layer->selectedSample != selectedAnnotationSample
        || layer->selectedOffset != selectedAnnotationFrequencyOffsetHz || !layer->matches(entries)) {
        annotationLayer.reset();
        QImage image(qCeil(bounds.width() * ratio), qCeil(bounds.height() * ratio),
                     QImage::Format_ARGB32_Premultiplied);
        if (image.isNull()) {
            drawAnnotations(painter, rect, sampleRange);
            return;
        }
        image.setDevicePixelRatio(ratio);
        image.fill(Qt::transparent);
        QPainter overlay(&image);
        overlay.setFont(painter.font());
        overlay.setRenderHints(painter.renderHints());
        overlay.translate(-bounds.topLeft());
        drawAnnotations(overlay, rect, sampleRange);
        overlay.end();
        annotationLayer.reset(new AnnotationLayer{
            std::move(image), rect, bounds, painter.font(), sampleRange.minimum, sampleRange.maximum,
            getStride(), rate, fixedFrequencyMinimumHz, fixedFrequencyMaximumHz,
            fixedFrequencyViewEnabled, selectedAnnotationEnabled, annotationVisibilityFilterEnabled,
            selectedAnnotationSample, selectedAnnotationFrequencyOffsetHz, channelLabel,
            channelLabelRow, visibleAnnotationIndices, entries});
    }
    painter.drawImage(bounds.topLeft(), annotationLayer->pixels);
}

void SpectrogramPlot::drawAnnotations(QPainter &painter, QRect &rect, range_t<size_t> sampleRange)
{
    const double annotationRate = sampleRate > 0 ? sampleRate : inputSource->rate();
    if (!(annotationRate > 0))
        return;
    // Pixel (from the top) at which 0 Hz sits
    int zero = rect.y() + rect.height() / 2;

    painter.save();
    QFontMetrics fm(painter.font());

    visibleAnnotationLocations.clear();
    if (annotationFont != painter.font() || annotationWidths.size() > 16384) {
        annotationWidths.clear();
        annotationFont = painter.font();
    }
    std::vector<QRect> occupiedLabelRects;
    if (!channelLabel.isEmpty())
        occupiedLabelRects.push_back(channelLabelRect(rect, fm));

    const auto placeAnnotationLabel = [&](int markerX, int preferredTop,
                                           const QString &text,
                                           bool selected) {
        const int labelHeight = fm.height() + 4;
        auto &advance = annotationWidths[text].first;
        if (!advance)
            advance = fm.horizontalAdvance(text) + 8;
        const int labelWidth = std::min(advance, std::max(1, rect.width() - 8));
        int labelX = markerX + 2;
        if (labelX + labelWidth > rect.right() + 1)
            labelX = markerX - labelWidth - 2;
        labelX = clamp(labelX, rect.left() + 2,
                       std::max(rect.left() + 2,
                                rect.right() - labelWidth - 1));

        const int minimumTop = rect.top() + 2;
        const int maximumTop = std::max(
            minimumTop, rect.bottom() - labelHeight - 1);
        const int preferred = clamp(preferredTop, minimumTop, maximumTop);
        const int laneStep = labelHeight + 2;
        std::vector<int> triedTops;
        const int laneCount = std::max(1, rect.height() / laneStep + 2);
        for (int lane = 0; lane < laneCount; ++lane) {
            const int offsets[] = {lane * laneStep, -lane * laneStep};
            const int offsetCount = lane == 0 ? 1 : 2;
            for (int index = 0; index < offsetCount; ++index) {
                const int top = clamp(
                    preferred + offsets[index], minimumTop, maximumTop);
                if (std::find(triedTops.begin(), triedTops.end(), top)
                    != triedTops.end())
                    continue;
                triedTops.push_back(top);
                const QRect candidate(labelX, top, labelWidth, labelHeight);
                const bool collision = std::any_of(
                    occupiedLabelRects.begin(), occupiedLabelRects.end(),
                    [&candidate](const QRect &occupied) {
                        return candidate.adjusted(-2, -1, 2, 1)
                            .intersects(occupied);
                    });
                if (!collision) {
                    occupiedLabelRects.push_back(candidate);
                    return candidate;
                }
            }
        }

        // Keep the selected annotation readable even if every lane is full.
        if (selected) {
            const QRect fallback(labelX, preferred, labelWidth, labelHeight);
            occupiedLabelRects.push_back(fallback);
            return fallback;
        }
        return QRect();
    };

    const auto paintAnnotation = [&](const Annotation &a, int annotationIndex,
                                     bool selected) {
        // A tune_transition interval only says that an invalid window happened
        // to contain a frequency change. The context event marks when the new
        // frequency was actually reported, so do not paint the redundant long
        // interval even if one reaches this renderer from another source.
        if (a.event == "tune_transition")
            return;
        const bool stateInterval = a.event == "data_invalid"
            || a.event == "calibration";
        if (a.sampleRange.minimum > sampleRange.maximum)
            return;
        // Only labels starting left of the viewport can extend an otherwise invisible box.
        size_t labelLength = 0;
        if (a.sampleRange.maximum < sampleRange.minimum) {
            auto &width = annotationWidths[a.label].second;
            if (!width)
                width = fm.boundingRect(a.label).width();
            labelLength = width * getStride();
        }

        // Check if:
        //  (1) End of annotation (might be maximum, or end of label text) is still visible in time
        //  (2) Part of the annotation is already visible in time
        //
        // Currently there is no check if the annotation is visible in frequency. This is a
        // possible performance improvement
        //
        size_t start = a.sampleRange.minimum;
        size_t end = std::max(a.sampleRange.minimum + labelLength, a.sampleRange.maximum);

        if (start <= sampleRange.maximum && end >= sampleRange.minimum) {
            double frequency = a.frequencyRange.maximum - a.centerFrequency;
            const qint64 relativeStart = static_cast<qint64>(a.sampleRange.minimum)
                - static_cast<qint64>(sampleRange.minimum);
            int x = static_cast<int>(relativeStart / getStride());
            int y = zero - frequency / annotationRate * rect.height();
            int height = (a.frequencyRange.maximum - a.frequencyRange.minimum)
                / annotationRate * rect.height();
            if (fixedFrequencyViewEnabled
                && fixedFrequencyMaximumHz > fixedFrequencyMinimumHz) {
                const double span = fixedFrequencyMaximumHz
                    - fixedFrequencyMinimumHz;
                y = rect.top() + static_cast<int>(std::floor(
                    (fixedFrequencyMaximumHz - a.frequencyRange.maximum)
                        / span * rect.height()));
                height = static_cast<int>(std::ceil(
                    (a.frequencyRange.maximum - a.frequencyRange.minimum)
                        / span * rect.height()));
            }
            height = std::max(height, 1);
            int width = std::max<int>((a.sampleRange.maximum - a.sampleRange.minimum) / getStride(), 1);
            if (stateInterval) {
                const int track = a.event == "data_invalid" ? 0
                                                             : 1;
                const int trackHeight = fm.height() + 4;
                // Keep state bars below collection channel labels. Long state
                // intervals should explain the data without tinting the entire
                // spectrogram and hiding the signal underneath.
                y = rect.top() + 7
                    + (channelLabelRow + 1) * (fm.height() + 10)
                    + track * trackHeight;
                height = trackHeight - 2;
            }
            QRect annotationRect(x, y, width, height);

            QColor color = Qt::white;
            bool fill = false;
            bool marker = false;
            if (a.event == "calibration") {
                color = QColor(255, 176, 0);
                fill = true;
            } else if (a.event == "data_invalid") {
                color = QColor(170, 60, 60);
                fill = true;
            } else if (a.event == "context") {
                color = QColor(40, 150, 255);
                marker = true;
            } else if (a.event == "gap") {
                color = QColor(255, 0, 200);
                fill = true;
            } else if (a.event == "state_event") {
                color = QColor(220, 220, 225);
                marker = true;
            }
            if (selected) {
                color = QColor(255, 55, 55);
                fill = !marker;
            }

            QRect labelRect;
            if (stateInterval) {
                QColor laneFill = color;
                laneFill.setAlpha(selected ? 190 : 125);
                painter.fillRect(annotationRect, laneFill);
                painter.setPen(QPen(color, selected ? 3 : 1,
                                    selected ? Qt::SolidLine : Qt::DashLine));
                painter.drawLine(x, rect.top(), x, rect.bottom());
                painter.drawLine(x + width, rect.top(), x + width, rect.bottom());
                painter.setPen(selected ? QColor(255, 255, 255) : QColor(20, 20, 22));
                labelRect = annotationRect.intersected(rect);
                occupiedLabelRects.push_back(labelRect);
                const QString labelText = fm.elidedText(
                    a.label, Qt::ElideRight,
                    std::max(0, labelRect.width() - 7));
                painter.drawText(labelRect.adjusted(4, 0, -3, 0),
                                 Qt::AlignLeft | Qt::AlignVCenter, labelText);
            } else if (marker) {
                painter.setPen(QPen(color, selected ? 4 : 2,
                                    a.event == "state_event"
                                        ? Qt::DashLine : Qt::SolidLine));
                painter.drawLine(x, rect.top(), x, rect.bottom());
            } else {
                painter.setPen(QPen(color, selected ? 4 : 1, Qt::SolidLine));
                if (fill) {
                    QColor translucent = color;
                    translucent.setAlpha(selected ? 105 : 70);
                    painter.fillRect(annotationRect, translucent);
                }
                painter.drawRect(annotationRect);
            }
            if (!stateInterval) {
                const int labelY = std::max(rect.top() + fm.height(), y - 2);
                labelRect = placeAnnotationLabel(
                    x, labelY - fm.ascent() - 2, a.label, selected);
                if (!labelRect.isEmpty()) {
                    painter.fillRect(
                        labelRect,
                        selected ? QColor(0, 0, 0, 210)
                                 : QColor(0, 0, 0, 150));
                    const QString labelText = fm.elidedText(
                        a.label, Qt::ElideRight,
                        std::max(0, labelRect.width() - 6));
                    painter.drawText(
                        labelRect.adjusted(3, 0, -3, 0),
                        Qt::AlignLeft | Qt::AlignVCenter, labelText);
                }
            }

            // Keep the clickable area aligned with what was painted. Point/context
            // markers span the full plot and receive a few pixels of horizontal
            // tolerance so a one-pixel line is practical to select.
            visibleAnnotationLocations.emplace_back(
                a, annotationIndex,
                marker
                    ? QRect(x - 3, 0, 7, rect.height())
                    : QRect(x, annotationRect.y() - rect.y(),
                            std::max(width, 3), height),
                labelRect.translated(0, -rect.y()));
        }
    };

    int selectedIndex = -1;
    double selectedFrequencyDistance = std::numeric_limits<double>::infinity();
    for (int i = 0; i < inputSource->annotationList.size(); ++i) {
        if (annotationVisibilityFilterEnabled
            && !visibleAnnotationIndices.contains(i)) {
            continue;
        }
        const Annotation &annotation = inputSource->annotationList.at(i);
        if (selectedAnnotationEnabled
            && annotation.sampleRange.minimum == selectedAnnotationSample) {
            const double frequencyOffset =
                (annotation.frequencyRange.minimum + annotation.frequencyRange.maximum)
                    / 2.0 - annotation.centerFrequency;
            const double distance = std::abs(
                frequencyOffset - selectedAnnotationFrequencyOffsetHz);
            if (distance < selectedFrequencyDistance) {
                selectedIndex = i;
                selectedFrequencyDistance = distance;
            }
        }
    }
    for (int i = 0; i < inputSource->annotationList.size(); ++i) {
        if (i != selectedIndex
            && (!annotationVisibilityFilterEnabled
                || visibleAnnotationIndices.contains(i))) {
            paintAnnotation(inputSource->annotationList.at(i), i, false);
        }
    }
    if (selectedIndex >= 0)
        paintAnnotation(inputSource->annotationList.at(selectedIndex),
                        selectedIndex, true);

    painter.restore();
}

QString *SpectrogramPlot::mouseAnnotationComment(const QMouseEvent *event) {
    auto pos = event->pos();
    int mouse_x = pos.x();
    int mouse_y = pos.y();

    for (auto& a : visibleAnnotationLocations) {
        if (!a.annotation.comment.isEmpty() && a.isInside(mouse_x, mouse_y)) {
            return &a.annotation.comment;
        }
    }
    return nullptr;
}

int SpectrogramPlot::annotationAt(const QPoint &position)
{
    // The selected annotation is painted last, so it wins where markers overlap.
    for (auto location = visibleAnnotationLocations.rbegin();
         location != visibleAnnotationLocations.rend(); ++location) {
        if (location->isInside(position.x(), position.y()))
            return location->annotationIndex;
    }
    return -1;
}

int SpectrogramPlot::manualAnnotationEdgesAt(const QPoint &position, int &annotationIndex,
                                             QRect &box) const
{
    constexpr int tolerance = 4;
    if (!sigmfAnnotationsEnabled)
        return 0;
    for (auto location = visibleAnnotationLocations.rbegin();
         location != visibleAnnotationLocations.rend(); ++location) {
        if (location->annotation.manualId < 0)
            continue;
        const QRect &bounds = location->bounds();
        const int left = bounds.x();
        const int right = bounds.x() + bounds.width();
        const int top = bounds.y();
        const int bottom = bounds.y() + bounds.height();
        if (position.x() < left - tolerance || position.x() > right + tolerance
            || position.y() < top - tolerance || position.y() > bottom + tolerance)
            continue;
        int edges = 0;
        const int toLeft = std::abs(position.x() - left);
        const int toRight = std::abs(position.x() - right);
        if (std::min(toLeft, toRight) <= tolerance)
            edges |= toLeft < toRight ? LeftEdge : RightEdge;
        const int toTop = std::abs(position.y() - top);
        const int toBottom = std::abs(position.y() - bottom);
        if (std::min(toTop, toBottom) <= tolerance)
            edges |= toTop < toBottom ? TopEdge : BottomEdge;
        if (edges == 0 && bounds.contains(position))
            edges = WholeBox;
        if (edges != 0) {
            annotationIndex = location->annotationIndex;
            box = bounds;
            return edges;
        }
    }
    return 0;
}

void SpectrogramPlot::paintMid(QPainter &painter, QRect &rect, range_t<size_t> sampleRange)
{
    if (!inputSource || inputSource->count() == 0)
        return;

    size_t sampleOffset = sampleRange.minimum % (getStride() * linesPerTile());
    size_t tileID = sampleRange.minimum - sampleOffset;
    int xoffset = sampleOffset / getStride();

    std::vector<size_t> visibleTiles{tileID};
    const size_t tileStride = static_cast<size_t>(getStride()) * linesPerTile();
    for (int x = linesPerTile() - xoffset; x < rect.right(); x += linesPerTile()) {
        tileID += tileStride;
        visibleTiles.push_back(tileID);
    }
    if (timeDecimation > SpectrogramDecimation::asynchronousThreshold)
        scheduleAsyncPixmapTiles(visibleTiles);

    // Paint first (possibly partial) tile
    painter.drawPixmap(
        QRect(rect.left(), rect.y(), linesPerTile() - xoffset, height()),
        *getPixmapTile(visibleTiles.front()),
        QRect(xoffset, 0, linesPerTile() - xoffset, height()));

    // Paint remaining tiles
    std::size_t tileIndex = 1;
    for (int x = linesPerTile() - xoffset;
         x < rect.right() && tileIndex < visibleTiles.size();
         x += linesPerTile(), ++tileIndex) {
        // TODO: don't draw past rect.right()
        // TODO: handle partial final tile
        painter.drawPixmap(
            QRect(x, rect.y(), linesPerTile(), height()),
            *getPixmapTile(visibleTiles[tileIndex]),
            QRect(0, 0, linesPerTile(), height()));
    }
}

QPixmap* SpectrogramPlot::getPixmapTile(size_t tile)
{
    const TileCacheKey key(fftSize, zoomLevel, timeDecimation, tile);
    QPixmap *obj = pixmapCache.object(key);
    if (obj != 0)
        return obj;

    if (timeDecimation > SpectrogramDecimation::asynchronousThreshold) {
        scheduleAsyncPixmapTiles({tile});
        if (pendingPixmap.size() != QSize(linesPerTile(), fftSize)) {
            pendingPixmap = QPixmap(linesPerTile(), fftSize);
            pendingPixmap.fill(QColor(8, 8, 8));
        }
        return &pendingPixmap;
    }

    float *fftTile = nullptr;
    std::vector<float> fixedPowers;
    const double effectiveRate = sampleRate > 0.0
        ? sampleRate : inputSource->rate();
    const bool remapBeforeMaxHold = fixedFrequencyViewEnabled
        && fixedFrequencyMaximumHz > fixedFrequencyMinimumHz
        && effectiveRate > 0.0;
    if (remapBeforeMaxHold) {
        fixedPowers.assign(tileSize,
                          -std::numeric_limits<float>::infinity());
        std::vector<float> line(fftSize);
        const int displayHeight = inputSource->realSignal()
            ? fftSize / 2 : fftSize;
        const int firstBin = inputSource->realSignal() ? fftSize / 2 : 0;
        const double span = fixedFrequencyMaximumHz - fixedFrequencyMinimumHz;
        const size_t baseStride = static_cast<size_t>(getFFTStride());
        for (int x = 0; x < linesPerTile(); ++x) {
            float *output = fixedPowers.data() + x * fftSize;
            for (int decimationBin = 0;
                 decimationBin < timeDecimation; ++decimationBin) {
                const size_t sample = tile
                    + (static_cast<size_t>(x) * timeDecimation
                       + decimationBin) * baseStride;
                getLine(line.data(), sample);
                const double center = centerFrequencyAt(sample);
                for (int frequencyBin = firstBin;
                     frequencyBin < fftSize; ++frequencyBin) {
                    const double offset =
                        (static_cast<double>(frequencyBin) + 0.5) / fftSize
                            * effectiveRate - effectiveRate / 2.0;
                    const int destinationY = static_cast<int>(std::floor(
                        (fixedFrequencyMaximumHz - (center + offset)) / span
                            * displayHeight));
                    if (destinationY >= 0 && destinationY < displayHeight) {
                        output[destinationY] = std::max(
                            output[destinationY], line[frequencyBin]);
                    }
                }
            }
        }
        fftTile = fixedPowers.data();
    } else {
        fftTile = getFFTTile(tile);
    }
    obj = new QPixmap(linesPerTile(), fftSize);
    AsyncTileRequest request{
        key, inputSource, powerMin, powerMax, {}, linesPerTile(),
        asyncState->generation.load(), fixedFrequencyViewEnabled,
        fixedFrequencyMinimumHz, fixedFrequencyMaximumHz,
        effectiveRate,
        inputSource->realSignal(), frequencyOverrideEnabled,
        frequencyOverrideHz, remapBeforeMaxHold};
    std::copy(std::begin(colormap), std::end(colormap), request.colormap.begin());
    QImage image = renderTileImage(fftTile, request);
    obj->convertFromImage(image);
    pixmapCache.insert(key, obj);
    return obj;
}

void SpectrogramPlot::scheduleAsyncPixmapTiles(const std::vector<size_t> &tiles)
{
    if (tiles.empty())
        return;

    bool startWorker = false;
    bool queuedWork = false;
    {
        std::lock_guard<std::mutex> lock(asyncState->mutex);
        // The worker pops from the back, so append the visible tiles in
        // reverse chronological order to process the earliest tile first.
        for (auto tile = tiles.rbegin(); tile != tiles.rend(); ++tile) {
            const TileCacheKey key(fftSize, zoomLevel, timeDecimation, *tile);
            if (pixmapCache.object(key) || pendingPixmapTiles.contains(key))
                continue;
            pendingPixmapTiles.insert(key);

            AsyncTileRequest request{
                key, inputSource, powerMin, powerMax, {}, linesPerTile(),
                asyncState->generation.load(), fixedFrequencyViewEnabled,
                fixedFrequencyMinimumHz, fixedFrequencyMaximumHz,
                sampleRate > 0.0 ? sampleRate : inputSource->rate(),
                inputSource->realSignal(), frequencyOverrideEnabled,
                frequencyOverrideHz, false,
            };
            std::copy(std::begin(colormap), std::end(colormap), request.colormap.begin());
            asyncState->requests.push_back(std::move(request));
            queuedWork = true;
        }
        if (queuedWork && !asyncState->workerRunning) {
            asyncState->workerRunning = true;
            startWorker = true;
        }
    }
    if (startWorker) {
        auto state = asyncState;
        (void)QtConcurrent::run([state]() { runAsyncSpectrogramWorker(state); });
    }
    if (queuedWork && !asyncTileTimer.isActive())
        asyncTileTimer.start();
}

void SpectrogramPlot::consumeAsyncPixmapTiles()
{
    std::vector<AsyncTileResult> results;
    {
        std::lock_guard<std::mutex> lock(asyncState->mutex);
        results.swap(asyncState->results);
    }

    bool changed = false;
    const auto generation = asyncState->generation.load();
    for (auto &result : results) {
        if (result.generation != generation)
            continue;
        auto pixmap = new QPixmap(QPixmap::fromImage(result.image));
        pixmapCache.insert(result.key, pixmap);
        if (result.complete)
            pendingPixmapTiles.remove(result.key);
        changed = true;
    }
    if (changed)
        emit repaint();
    if (pendingPixmapTiles.isEmpty())
        asyncTileTimer.stop();
}

void SpectrogramPlot::invalidateAsyncTiles()
{
    if (!asyncState)
        return;
    asyncState->generation.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(asyncState->mutex);
        asyncState->requests.clear();
        asyncState->results.clear();
    }
    pendingPixmapTiles.clear();
    pendingPixmap = QPixmap();
    asyncTileTimer.stop();
}

float* SpectrogramPlot::getFFTTile(size_t tile)
{
    return getFFTTile(tile, timeDecimation);
}

float* SpectrogramPlot::getFFTTile(size_t tile, int decimation)
{
    const TileCacheKey key(fftSize, zoomLevel, decimation, tile);
    std::array<float, tileSize>* obj = fftCache.object(key);
    if (obj != nullptr)
        return obj->data();

    std::array<float, tileSize>* destStorage = new std::array<float, tileSize>;
    if (decimation == 1) {
        float *ptr = destStorage->data();
        size_t sample = tile;
        while ((ptr - destStorage->data()) < tileSize) {
            getLine(ptr, sample);
            sample += getFFTStride();
            ptr += fftSize;
        }
    } else if ((decimation & (decimation - 1)) != 0) {
        // The recursive cache below combines equal halves and therefore only
        // represents powers of two exactly. Fit-to-file may request any integer
        // decimation, so compute small non-power-of-two levels directly.
        const size_t baseStride = static_cast<size_t>(getFFTStride());
        std::vector<float> line(fftSize);
        for (int outputLine = 0; outputLine < linesPerTile(); ++outputLine) {
            float *output = destStorage->data() + outputLine * fftSize;
            std::fill(output, output + fftSize,
                      -std::numeric_limits<float>::infinity());
            for (int bin = 0; bin < decimation; ++bin) {
                const size_t sample = tile
                    + (static_cast<size_t>(outputLine) * decimation + bin)
                        * baseStride;
                getLine(line.data(), sample);
                for (int frequency = 0; frequency < fftSize; ++frequency)
                    output[frequency] = std::max(output[frequency], line[frequency]);
            }
        }
    } else {
        const int lowerDecimation = decimation / 2;
        const int halfLines = linesPerTile() / 2;
        const float *firstHalf = getFFTTile(tile, lowerDecimation);
        SpectrogramDecimation::maxHoldPairs(
            destStorage->data(), firstHalf, halfLines, fftSize);

        const size_t secondTile = tile
            + static_cast<size_t>(getFFTStride()) * lowerDecimation * linesPerTile();
        const float *secondHalf = getFFTTile(secondTile, lowerDecimation);
        SpectrogramDecimation::maxHoldPairs(
            destStorage->data() + halfLines * fftSize,
            secondHalf, halfLines, fftSize);
    }
    fftCache.insert(key, destStorage);
    return destStorage->data();
}

void SpectrogramPlot::getLine(float *dest, size_t sample)
{
    if (inputSource && fft)
        computeSpectrumLine(*inputSource, *fft, window.data(), fftSize, sample, dest);
}

size_t SpectrogramPlot::getStride()
{
    return static_cast<size_t>(getFFTStride()) * timeDecimation;
}

int SpectrogramPlot::getFFTStride()
{
    return fftSize / zoomLevel;
}

float SpectrogramPlot::getTunerPhaseInc()
{
    auto freq = 0.5f - tuner.centre() / (float)fftSize;
    return freq * Tau;
}

std::vector<float> SpectrogramPlot::getTunerTaps()
{
    float cutoff = tuner.deviation() / (float)fftSize;
    float gain = pow(10.0f, powerMax / -10.0f);
    auto atten = 60.0f;
    auto len = estimate_req_filter_len(std::min(cutoff, 0.05f), atten);
    auto taps = std::vector<float>(len);
    liquid_firdes_kaiser(len, cutoff, atten, 0.0f, taps.data());
    std::transform(taps.begin(), taps.end(), taps.begin(),
                   std::bind(std::multiplies<float>(), std::placeholders::_1, gain));
    return taps;
}

int SpectrogramPlot::linesPerTile()
{
    return tileSize / fftSize;
}

bool SpectrogramPlot::mouseEvent(QEvent::Type type, QMouseEvent *event)
{
    if (sigmfAnnotationsEnabled && type == QEvent::MouseButtonPress
        && event->button() == Qt::LeftButton) {
        const auto position = event->pos();
        // The selected annotation is painted last, so search the hit regions in
        // reverse painting order when multiple markers overlap.
        for (auto location = visibleAnnotationLocations.rbegin();
             location != visibleAnnotationLocations.rend(); ++location) {
            if (!location->isInside(position.x(), position.y()))
                continue;
            const auto &annotation = location->annotation;
            const double frequency =
                (annotation.frequencyRange.minimum
                 + annotation.frequencyRange.maximum) / 2.0;
            emit annotationActivated(
                location->annotationIndex,
                static_cast<quint64>(annotation.sampleRange.minimum),
                frequency - annotation.centerFrequency);
            return true;
        }
    }

    if (tunerEnabled())
        return tuner.mouseEvent(type, event);

    return false;
}

void SpectrogramPlot::leaveEvent()
{
    if (tunerEnabled())
        tuner.leaveEvent();
}

std::shared_ptr<AbstractSampleSource> SpectrogramPlot::output()
{
    return tunerTransform;
}

void SpectrogramPlot::setFFTSize(int size)
{
    if (size == fftSize && fft) {
        setHeight(inputSource->realSignal() ? fftSize / 2 : fftSize);
        tuner.setHeight(height());
        return;
    }
    float sizeScale = float(size) / float(fftSize);
    fftSize = size;
    fft.reset(new FFT(fftSize));

    window = hannWindow(fftSize);

    if (inputSource->realSignal()) {
        setHeight(fftSize/2);
    } else {
        setHeight(fftSize);
    }
    auto dev = tuner.deviation();
    auto centre = tuner.centre();
    tuner.setHeight(height());
    tuner.setDeviation( dev * sizeScale );
    tuner.setCentre( centre * sizeScale );
    invalidateAsyncTiles();
}

void SpectrogramPlot::setPowerMax(int power)
{
    powerMax = power;
    pixmapCache.clear();
    invalidateAsyncTiles();
    tunerMoved();
}

void SpectrogramPlot::setPowerMin(int power)
{
    powerMin = power;
    pixmapCache.clear();
    invalidateAsyncTiles();
}

void SpectrogramPlot::setZoomLevel(int zoom)
{
    if (zoomLevel != zoom)
        invalidateAsyncTiles();
    zoomLevel = zoom;
}

void SpectrogramPlot::setTimeDecimation(int decimation)
{
    decimation = std::max(1, decimation);
    if (timeDecimation != decimation)
        invalidateAsyncTiles();
    timeDecimation = decimation;
}

void SpectrogramPlot::setSampleRate(double rate)
{
    sampleRate = rate;
}

void SpectrogramPlot::enableScales(bool enabled)
{
   frequencyScaleEnabled = enabled;
}

void SpectrogramPlot::enableAbsoluteFrequencyScale(bool enabled)
{
    absoluteFrequencyScaleEnabled = enabled;
}

void SpectrogramPlot::setFixedFrequencyView(bool enabled, double minimumHz,
                                            double maximumHz)
{
    enabled = enabled && maximumHz > minimumHz;
    if (fixedFrequencyViewEnabled == enabled
        && fixedFrequencyMinimumHz == minimumHz
        && fixedFrequencyMaximumHz == maximumHz)
        return;
    fixedFrequencyViewEnabled = enabled;
    fixedFrequencyMinimumHz = minimumHz;
    fixedFrequencyMaximumHz = maximumHz;
    pixmapCache.clear();
    invalidateAsyncTiles();
    emit repaint();
}

void SpectrogramPlot::setFrequencyOverride(double frequencyHz, bool enabled)
{
    const bool changed = frequencyOverrideHz != frequencyHz
        || frequencyOverrideEnabled != enabled;
    frequencyOverrideHz = frequencyHz;
    frequencyOverrideEnabled = enabled;
    if (changed && fixedFrequencyViewEnabled) {
        pixmapCache.clear();
        invalidateAsyncTiles();
    }
}

void SpectrogramPlot::enableAnnotations(bool enabled)
{
    sigmfAnnotationsEnabled = enabled;
    if (!enabled) {
        annotationLayer.reset();
        annotationWidths.clear();
    }
}

void SpectrogramPlot::setAnnotationVisibilityFilter(
    bool enabled, const QSet<int> &visibleIndices)
{
    if (annotationVisibilityFilterEnabled == enabled
        && visibleAnnotationIndices == visibleIndices) {
        return;
    }
    annotationVisibilityFilterEnabled = enabled;
    visibleAnnotationIndices = visibleIndices;
    emit repaint();
}

bool SpectrogramPlot::isAnnotationsEnabled(void)
{
    return sigmfAnnotationsEnabled;
}

void SpectrogramPlot::clearSelectedAnnotation()
{
    if (!selectedAnnotationEnabled)
        return;
    selectedAnnotationEnabled = false;
    emit repaint();
}

void SpectrogramPlot::setSelectedAnnotation(size_t sample,
                                            double frequencyOffsetHz)
{
    if (selectedAnnotationEnabled && selectedAnnotationSample == sample
        && selectedAnnotationFrequencyOffsetHz == frequencyOffsetHz)
        return;
    selectedAnnotationEnabled = true;
    selectedAnnotationSample = sample;
    selectedAnnotationFrequencyOffsetHz = frequencyOffsetHz;
    emit repaint();
}

bool SpectrogramPlot::tunerEnabled()
{
    return (tunerTransform->subscriberCount() > 0);
}

void SpectrogramPlot::tunerMoved()
{
    tunerTransform->setFrequency(getTunerPhaseInc());
    tunerTransform->setTaps(getTunerTaps());
    tunerTransform->setRelativeBandwith(tuner.deviation() * 2.0 / height());

    // TODO: for invalidating traceplot cache, this shouldn't really go here
    QPixmapCache::clear();

    emit repaint();
}

uint qHash(const TileCacheKey &key, uint seed)
{
    return key.fftSize ^ key.zoomLevel ^ key.timeDecimation ^ key.sample ^ seed;
}
