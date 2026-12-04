/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "periodogrampanel.h"
#include "collectionchannelcolor.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

// 1, 2 or 5 times a power of ten, near span / targetCount.
double niceStep(double span, int targetCount)
{
    const double raw = span / std::max(1, targetCount);
    const double magnitude = std::pow(10.0, std::floor(std::log10(raw)));
    for (double multiple : {1.0, 2.0, 5.0}) {
        if (raw <= multiple * magnitude)
            return multiple * magnitude;
    }
    return 10.0 * magnitude;
}

QString frequencyText(double hz, double largestHz, double stepHz, bool signedOffset)
{
    struct Unit { double scale; const char *name; };
    const Unit units[] = {{1e9, "GHz"}, {1e6, "MHz"}, {1e3, "kHz"}, {1.0, "Hz"}};
    Unit unit = units[3];
    for (const Unit &candidate : units) {
        if (std::abs(largestHz) >= candidate.scale) {
            unit = candidate;
            break;
        }
    }
    const int decimals = std::max(0, static_cast<int>(
        std::ceil(-std::log10(stepHz / unit.scale) - 1e-9)));
    const QString number = QString::number(hz / unit.scale, 'f', decimals);
    const QString sign = signedOffset && hz > 0.0 ? QStringLiteral("+") : QString();
    return sign + number + QLatin1Char(' ') + QLatin1String(unit.name);
}

}

std::vector<PeriodogramReading> periodogramReadingsAt(
    const std::vector<PeriodogramTrace> &traces, double frequencyHz)
{
    std::vector<PeriodogramReading> readings;
    for (std::size_t index = 0; index < traces.size(); ++index) {
        const auto &trace = traces[index];
        if (trace.power.empty() || !(trace.binHz > 0.0))
            continue;
        const double bin = std::round((frequencyHz - trace.firstBinHz) / trace.binHz);
        if (bin < 0.0 || bin >= static_cast<double>(trace.power.size()))
            continue;
        const auto nearest = static_cast<std::size_t>(bin);
        readings.push_back({index, trace.firstBinHz + trace.binHz * bin, trace.power[nearest]});
    }
    return readings;
}

std::vector<PeriodogramAxisSegment> periodogramSegments(
    const std::vector<PeriodogramTrace> &traces)
{
    std::vector<PeriodogramAxisSegment> bands;
    double widestBin = 0.0;
    for (const auto &trace : traces) {
        if (trace.power.empty())
            continue;
        bands.push_back({trace.firstBinHz,
                         trace.firstBinHz + trace.binHz * (trace.power.size() - 1)});
        widestBin = std::max(widestBin, trace.binHz);
    }
    std::sort(bands.begin(), bands.end(),
              [](const PeriodogramAxisSegment &a, const PeriodogramAxisSegment &b) {
                  return a.lowHz < b.lowHz;
              });

    std::vector<PeriodogramAxisSegment> segments;
    for (const auto &band : bands) {
        // Bands one bin apart are adjacent, not separated by a gap.
        if (!segments.empty() && band.lowHz <= segments.back().highHz + widestBin)
            segments.back().highHz = std::max(segments.back().highHz, band.highHz);
        else
            segments.push_back(band);
    }
    return segments;
}

PeriodogramAxis::PeriodogramAxis(std::vector<PeriodogramAxisSegment> segments, double left,
                                 double width, double gap)
    : parts(std::move(segments)), left(left), gap(gap)
{
    double totalHz = 0.0;
    for (const auto &part : parts)
        totalHz += part.highHz - part.lowHz;
    const double drawable = width - gap * std::max<std::size_t>(parts.size(), 1) + gap;
    if (totalHz > 0.0 && drawable > 0.0)
        pixelsPerHz = drawable / totalHz;
}

double PeriodogramAxis::segmentLeft(std::size_t segment) const
{
    double x = left;
    for (std::size_t index = 0; index < segment; ++index)
        x += (parts[index].highHz - parts[index].lowHz) * pixelsPerHz + gap;
    return x;
}

double PeriodogramAxis::segmentRight(std::size_t segment) const
{
    return segmentLeft(segment) + (parts[segment].highHz - parts[segment].lowHz) * pixelsPerHz;
}

double PeriodogramAxis::xFor(double hz) const
{
    for (std::size_t index = 0; index < parts.size(); ++index) {
        if (hz >= parts[index].lowHz && hz <= parts[index].highHz)
            return segmentLeft(index) + (hz - parts[index].lowHz) * pixelsPerHz;
    }
    return std::numeric_limits<double>::quiet_NaN();
}

bool PeriodogramAxis::frequencyAt(double x, double &hz) const
{
    if (!(pixelsPerHz > 0.0))
        return false;
    for (std::size_t index = 0; index < parts.size(); ++index) {
        const double segmentStart = segmentLeft(index);
        if (x >= segmentStart && x <= segmentRight(index)) {
            hz = parts[index].lowHz + (x - segmentStart) / pixelsPerHz;
            return true;
        }
    }
    return false;
}

class PeriodogramPlot : public QWidget
{
public:
    PeriodogramPlot(const std::vector<PeriodogramTrace> &traces,
                    const std::vector<PeriodogramAxisSegment> &segments, QWidget *parent)
        : QWidget(parent), traces(traces), segments(segments)
    {
        setMinimumSize(200, 120);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMouseTracking(true);
    }

    int powerMin = -100;
    int powerMax = 0;
    bool absoluteFrequency = false;

protected:
    void mouseMoveEvent(QMouseEvent *event) override
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        hoverPosition = event->position().toPoint();
#else
        hoverPosition = event->pos();
#endif
        hovering = true;
        update();
    }

    void leaveEvent(QEvent *) override
    {
        hovering = false;
        update();
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), Qt::black);
        const QFontMetrics metrics(font());
        const QRect area = rect().adjusted(metrics.horizontalAdvance("-100 dB") + 10,
                                           8, -10, -(metrics.height() + 8));
        if (traces.empty() || segments.empty() || area.width() < 10 || area.height() < 10)
            return;
        for (const auto &segment : segments) {
            if (!(segment.highHz > segment.lowHz))
                return;
        }

        const PeriodogramAxis axis(segments, area.left(), area.width(), segmentGap);
        const double bottomDb = std::min(powerMin, powerMax - 1);
        const double topDb = powerMax;
        const auto xFor = [&axis](double hz) { return axis.xFor(hz); };
        const auto yFor = [&](double db) {
            const double clamped = std::min(topDb, std::max(bottomDb, db));
            return area.bottom() - (clamped - bottomDb) / (topDb - bottomDb) * area.height();
        };

        const QColor gridColor(70, 70, 70);
        const QColor textColor(190, 190, 190);
        double largestHz = 0.0;
        for (const auto &segment : segments)
            largestHz = std::max({largestHz, std::abs(segment.lowHz), std::abs(segment.highHz)});

        const double dbStep = niceStep(topDb - bottomDb, std::max(2, area.height() / 40));
        for (double db = std::ceil(bottomDb / dbStep) * dbStep; db <= topDb + 1e-9;
             db += dbStep) {
            const int y = static_cast<int>(std::lround(yFor(db)));
            painter.setPen(textColor);
            painter.drawText(QRect(0, y - metrics.height() / 2, area.left() - 5, metrics.height()),
                             Qt::AlignRight | Qt::AlignVCenter,
                             QStringLiteral("%1 dB").arg(db, 0, 'f', dbStep < 1.0 ? 1 : 0));
        }

        for (std::size_t index = 0; index < segments.size(); ++index) {
            const auto &segment = segments[index];
            const int left = static_cast<int>(std::lround(axis.segmentLeft(index)));
            const int right = static_cast<int>(std::lround(axis.segmentRight(index)));
            painter.setPen(gridColor);
            painter.drawRect(QRect(QPoint(left, area.top()), QPoint(right, area.bottom())));
            for (double db = std::ceil(bottomDb / dbStep) * dbStep; db <= topDb + 1e-9;
                 db += dbStep) {
                const int y = static_cast<int>(std::lround(yFor(db)));
                painter.drawLine(left, y, right, y);
            }

            const double spanHz = segment.highHz - segment.lowHz;
            const double hzStep = niceStep(spanHz, std::max(1, (right - left) / 110));
            for (double hz = std::ceil(segment.lowHz / hzStep) * hzStep;
                 hz <= segment.highHz + 1e-9; hz += hzStep) {
                const int x = static_cast<int>(std::lround(axis.xFor(std::min(hz, segment.highHz))));
                painter.setPen(gridColor);
                painter.drawLine(x, area.top(), x, area.bottom());
                painter.setPen(textColor);
                const QString label = frequencyText(
                    std::abs(hz) < hzStep / 2 ? 0.0 : hz, largestHz, hzStep, !absoluteFrequency);
                const int width = metrics.horizontalAdvance(label);
                painter.drawText(std::max(0, std::min(x - width / 2, rect().width() - width)),
                                 area.bottom() + 4 + metrics.ascent(), label);
            }

            if (index + 1 < segments.size()) {
                // Two slanted strokes mark the skipped frequencies.
                const int middle = right + static_cast<int>(segmentGap / 2);
                painter.setPen(QPen(textColor, 1.5));
                for (int offset : {-3, 3}) {
                    painter.drawLine(middle + offset - 3, area.bottom() + 5,
                                     middle + offset + 3, area.bottom() - 5);
                    painter.drawLine(middle + offset - 3, area.top() + 5,
                                     middle + offset + 3, area.top() - 5);
                }
            }
        }

        painter.setClipRect(area.adjusted(0, 0, 1, 1));
        painter.setRenderHint(QPainter::Antialiasing, true);
        for (const auto &trace : traces) {
            if (!trace.maxHold.empty()) {
                QColor held = trace.color;
                held.setAlpha(110);
                painter.setPen(QPen(held, 1.0));
                painter.drawPath(tracePath(trace, trace.maxHold, xFor, yFor));
            }
        }
        for (const auto &trace : traces) {
            painter.setPen(QPen(trace.color, 1.5));
            painter.drawPath(tracePath(trace, trace.power, xFor, yFor));
        }

        std::vector<PeriodogramReading> readings;
        double hoverHz = 0.0;
        if (hovering && area.contains(hoverPosition)
            && axis.frequencyAt(hoverPosition.x(), hoverHz))
            readings = periodogramReadingsAt(traces, hoverHz);
        if (!readings.empty()) {
            const double markerX = xFor(readings.front().frequencyHz);
            painter.setPen(QPen(QColor(220, 220, 220), 1.0, Qt::DashLine));
            painter.drawLine(QPointF(markerX, area.top()), QPointF(markerX, area.bottom()));
            for (const auto &reading : readings) {
                if (!std::isfinite(reading.power) || std::isnan(xFor(reading.frequencyHz)))
                    continue;
                painter.setPen(QPen(Qt::white, 1.5));
                painter.setBrush(traces[reading.trace].color);
                painter.drawEllipse(QPointF(xFor(reading.frequencyHz), yFor(reading.power)),
                                    4.0, 4.0);
            }
            painter.setBrush(Qt::NoBrush);
        }
        painter.setClipping(false);
        if (!readings.empty())
            paintReadout(painter, metrics, area, readings, largestHz);

        if (traces.size() > 1) {
            int y = area.top() + 4;
            for (const auto &trace : traces) {
                const int width = metrics.horizontalAdvance(trace.label);
                const int x = area.right() - width - 8;
                painter.fillRect(QRect(x - 16, y + metrics.height() / 2 - 2, 12, 4), trace.color);
                painter.setPen(textColor);
                painter.drawText(x, y + metrics.ascent(), trace.label);
                y += metrics.height() + 2;
            }
        }
    }

private:
    static constexpr double segmentGap = 16.0;
    const std::vector<PeriodogramTrace> &traces;
    const std::vector<PeriodogramAxisSegment> &segments;
    QPoint hoverPosition;
    bool hovering = false;

    void paintReadout(QPainter &painter, const QFontMetrics &metrics, const QRect &area,
                      const std::vector<PeriodogramReading> &readings, double largestHz)
    {
        const auto &first = readings.front();
        // One digit finer than a bin, so neighbouring bins read differently.
        QStringList lines{frequencyText(first.frequencyHz, largestHz,
                                        traces[first.trace].binHz / 10.0,
                                        !absoluteFrequency)};
        for (const auto &reading : readings) {
            const QString power = std::isfinite(reading.power)
                ? QStringLiteral("%1 dB").arg(reading.power, 0, 'f', 1) : tr("no data");
            lines.push_back(traces.size() > 1
                ? traces[reading.trace].label + QStringLiteral(": ") + power : power);
        }

        const int swatch = traces.size() > 1 ? 16 : 0;
        int width = 0;
        for (int line = 0; line < lines.size(); ++line)
            width = std::max(width, metrics.horizontalAdvance(lines[line]) + (line > 0 ? swatch : 0));
        const int lineHeight = metrics.height() + 2;
        QRect box(0, 0, width + 16, lines.size() * lineHeight + 10);
        box.moveTopLeft(hoverPosition + QPoint(14, 14));
        if (box.right() > area.right())
            box.moveRight(hoverPosition.x() - 14);
        if (box.bottom() > area.bottom())
            box.moveBottom(hoverPosition.y() - 14);

        painter.fillRect(box, QColor(20, 20, 20, 230));
        painter.setPen(QColor(120, 120, 120));
        painter.drawRect(box);
        int y = box.top() + 5;
        for (int line = 0; line < lines.size(); ++line) {
            int x = box.left() + 8;
            if (line > 0 && swatch > 0) {
                const auto &color = traces[readings[line - 1].trace].color;
                painter.fillRect(QRect(x, y + lineHeight / 2 - 2, 12, 4), color);
                x += swatch;
            }
            painter.setPen(QColor(230, 230, 230));
            painter.drawText(x, y + metrics.ascent(), lines[line]);
            y += lineHeight;
        }
    }

    template<typename XFor, typename YFor>
    static QPainterPath tracePath(const PeriodogramTrace &trace, const std::vector<float> &power,
                                  XFor xFor, YFor yFor)
    {
        QPainterPath path;
        bool drawing = false;
        for (std::size_t bin = 0; bin < power.size(); ++bin) {
            const double x = xFor(trace.firstBinHz + trace.binHz * bin);
            if (!std::isfinite(power[bin]) || std::isnan(x)) {
                drawing = false;
                continue;
            }
            const QPointF point(x, yFor(power[bin]));
            if (drawing) {
                path.lineTo(point);
            } else {
                path.moveTo(point);
                drawing = true;
            }
        }
        return path;
    }
};

PeriodogramPanel::PeriodogramPanel(const QString &title, QWidget *parent)
    : QDockWidget(title, parent)
{
    setObjectName(QStringLiteral("periodogramPanel"));
    auto contents = new QWidget(this);
    auto layout = new QVBoxLayout(contents);
    layout->setContentsMargins(6, 6, 6, 6);

    play = new QAction(tr("Play"), this);
    play->setObjectName(QStringLiteral("playAction"));
    play->setCheckable(true);
    play->setShortcut(QKeySequence(Qt::Key_Space));
    play->setToolTip(tr("Play or pause (Space)"));
    connect(play, &QAction::toggled, this, &PeriodogramPanel::setPlaying);
    auto playButton = new QToolButton(contents);
    playButton->setObjectName(QStringLiteral("playButton"));
    playButton->setDefaultAction(play);

    speedComboBox = new QComboBox(contents);
    speedComboBox->setObjectName(QStringLiteral("playbackSpeedComboBox"));
    speedComboBox->setToolTip(tr("Seconds of recording played per second; 1× is real time"));
    for (double speed : {4.0, 2.0, 1.0, 0.5, 0.1, 0.01, 0.001})
        speedComboBox->addItem(QString::number(speed) + QStringLiteral("×"), speed);
    speedComboBox->setCurrentIndex(speedComboBox->findText(QStringLiteral("1×")));
    connect(speedComboBox, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
            this, [this](int index) { clock.setSpeed(speedComboBox->itemData(index).toDouble()); });

    loopCheckBox = new QCheckBox(tr("Loop"), contents);
    loopCheckBox->setObjectName(QStringLiteral("loopCheckBox"));
    connect(loopCheckBox, &QCheckBox::toggled, this,
            [this](bool looping) { clock.setLooping(looping); });

    timeLabel = new QLabel(contents);
    timeLabel->setObjectName(QStringLiteral("playheadTimeLabel"));
    timeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto transport = new QHBoxLayout;
    transport->addWidget(playButton);
    transport->addWidget(speedComboBox);
    transport->addWidget(loopCheckBox);
    transport->addStretch(1);
    transport->addWidget(timeLabel);
    layout->addLayout(transport);

    averageSpinBox = new QSpinBox(contents);
    averageSpinBox->setObjectName(QStringLiteral("averageSpinBox"));
    averageSpinBox->setRange(1, 64);
    averageSpinBox->setSuffix(tr(" FFT"));
    averageSpinBox->setToolTip(tr("Consecutive FFTs averaged around the playhead"));
    connect(averageSpinBox, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged),
            this, [this]() { updateTraces(false); });

    maxHoldCheckBox = new QCheckBox(tr("Max hold"), contents);
    maxHoldCheckBox->setObjectName(QStringLiteral("maxHoldCheckBox"));
    connect(maxHoldCheckBox, &QCheckBox::toggled, this, [this](bool) { resetMaxHold(); });
    auto resetButton = new QPushButton(tr("Reset"), contents);
    resetButton->setObjectName(QStringLiteral("resetMaxHoldButton"));
    connect(resetButton, &QPushButton::clicked, this, &PeriodogramPanel::resetMaxHold);

    auto options = new QHBoxLayout;
    options->addWidget(new QLabel(tr("Average:"), contents));
    options->addWidget(averageSpinBox);
    options->addSpacing(12);
    options->addWidget(maxHoldCheckBox);
    options->addWidget(resetButton);
    options->addStretch(1);
    layout->addLayout(options);

    plot = new PeriodogramPlot(currentTraces, currentSegments, contents);
    plot->setObjectName(QStringLiteral("periodogramPlot"));
    layout->addWidget(plot, 1);
    setWidget(contents);

    frameTimer.setInterval(33);
    connect(&frameTimer, &QTimer::timeout, this, &PeriodogramPanel::frameTick);
    updateTimeLabel();
}

bool PeriodogramPanel::event(QEvent *event)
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

void PeriodogramPanel::showEvent(QShowEvent *event)
{
    // Qt would open a floating panel at its docked size and spot; the first
    // time, open it as a window over the middle of the main window instead.
    if (isFloating() && !placedAsWindow && parentWidget()
        && parentWidget()->window()->isVisible()) {
        placedAsWindow = true;
        const QRect mainWindow = parentWidget()->window()->frameGeometry();
        QRect placement(0, 0, std::min(900, mainWindow.width() * 4 / 5),
                        std::min(520, mainWindow.height() * 4 / 5));
        placement.moveCenter(mainWindow.center());
        setGeometry(placement);
    }
    QDockWidget::showEvent(event);
}

void PeriodogramPanel::toggleFloatingMaximized()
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

void PeriodogramPanel::setChannels(const std::vector<PeriodogramChannel> &newChannels,
                                   double rate)
{
    play->setChecked(false);
    channels = newChannels;
    channelVisible.assign(channels.size(), true);
    std::uint64_t length = 0;
    for (const auto &channel : channels) {
        if (channel.source)
            length = std::max<std::uint64_t>(length, channel.source->count());
    }
    clock.setLength(length);
    clock.seek(0);
    hoverValid = false;
    currentTraces.clear();
    setSampleRate(rate);
    emit playheadMoved(clock.position(), false);
}

void PeriodogramPanel::setSampleRate(double rate)
{
    sampleRate = rate;
    clock.setSampleRate(rate);
    updateTraces(false);
    updateTimeLabel();
}

void PeriodogramPanel::setFFTSize(int size)
{
    if (size == fftSize)
        return;
    fftSize = size;
    calculator.reset();
    currentTraces.clear();
    updateTraces(false);
}

void PeriodogramPanel::setPowerMin(int power)
{
    plot->powerMin = power;
    plot->update();
}

void PeriodogramPanel::setPowerMax(int power)
{
    plot->powerMax = power;
    plot->update();
}

void PeriodogramPanel::setAbsoluteFrequency(bool absolute)
{
    absoluteFrequency = absolute;
    plot->absoluteFrequency = absolute;
    updateTraces(false);
}

void PeriodogramPanel::setFrequencyOverride(double frequencyHz, bool enabled)
{
    frequencyOverrideHz = frequencyHz;
    frequencyOverrideEnabled = enabled;
    updateTraces(false);
}

void PeriodogramPanel::setFixedFrequencyView(bool fixed)
{
    fixedFrequencyView = fixed;
    updateSegments();
    plot->update();
}

void PeriodogramPanel::updateSegments()
{
    bool haveExtent = false;
    double lowestHz = 0.0;
    double highestHz = 0.0;
    if (fixedFrequencyView && absoluteFrequency) {
        // Every channel's whole tuning range, hidden channels included, as the
        // spectrogram's Fixed RF span does.
        for (const auto &channel : channels) {
            const auto &source = channel.source;
            double lowestCenter = frequencyOverrideHz;
            double highestCenter = frequencyOverrideHz;
            if (!source || (!frequencyOverrideEnabled
                            && !source->centerFrequencyRange(lowestCenter, highestCenter)))
                continue;
            const double rate = sampleRate > 0.0 ? sampleRate : source->rate();
            if (!(rate > 0.0))
                continue;
            const double low = source->realSignal() ? lowestCenter : lowestCenter - rate / 2.0;
            const double high = highestCenter + rate / 2.0;
            lowestHz = haveExtent ? std::min(lowestHz, low) : low;
            highestHz = haveExtent ? std::max(highestHz, high) : high;
            haveExtent = true;
        }
    }
    currentSegments = haveExtent
        ? std::vector<PeriodogramAxisSegment>{{lowestHz, highestHz}}
        : periodogramSegments(currentTraces);
}

void PeriodogramPanel::setChannelVisible(int channel, bool visible)
{
    if (channel < 0 || channel >= static_cast<int>(channelVisible.size()))
        return;
    channelVisible[channel] = visible;
    updateTraces(false);
}

void PeriodogramPanel::seek(quint64 sample)
{
    clock.seek(sample);
    updateTraces(false);
    updateTimeLabel();
    emit playheadMoved(clock.position(), clock.isPlaying());
}

void PeriodogramPanel::setHoverPosition(quint64 sample, double, double, QString, bool valid)
{
    hoverValid = valid;
    hoverSample = sample;
    if (!clock.isPlaying()) {
        updateTraces(false);
        updateTimeLabel();
    }
}

void PeriodogramPanel::advanceBy(double wallSeconds)
{
    clock.advance(wallSeconds);
    updateTraces(true);
    updateTimeLabel();
    if (!clock.isPlaying())
        play->setChecked(false);
    emit playheadMoved(clock.position(), clock.isPlaying());
}

void PeriodogramPanel::setPlaying(bool playing)
{
    clock.setPlaying(playing);
    play->setText(clock.isPlaying() ? tr("Pause") : tr("Play"));
    if (!clock.isPlaying()) {
        frameTimer.stop();
        if (play->isChecked())
            play->setChecked(false);
        updateTraces(false);
        return;
    }
    frameClock.start();
    frameTimer.start();
    updateTraces(false);
    updateTimeLabel();
    emit playheadMoved(clock.position(), true);
}

void PeriodogramPanel::frameTick()
{
    const double elapsed = frameClock.nsecsElapsed() / 1.0e9;
    frameClock.restart();
    advanceBy(elapsed);
}

quint64 PeriodogramPanel::displayedSample() const
{
    return !clock.isPlaying() && hoverValid ? hoverSample : clock.position();
}

void PeriodogramPanel::updateTraces(bool accumulateMaxHold)
{
    if (!calculator || calculator->fftSize() != fftSize)
        calculator.reset(new PeriodogramCalculator(fftSize));

    const size_t sample = static_cast<size_t>(displayedSample());
    std::vector<PeriodogramTrace> traces;
    for (std::size_t index = 0; index < channels.size(); ++index) {
        const auto &source = channels[index].source;
        if (!source || !channelVisible[index])
            continue;
        std::vector<float> power = calculator->compute(*source, sample, averageSpinBox->value());
        const bool real = source->realSignal();
        if (real)
            power.erase(power.begin(), power.begin() + fftSize / 2);

        const double rate = sampleRate > 0.0 ? sampleRate : source->rate();
        double centerHz = 0.0;
        if (absoluteFrequency && frequencyOverrideEnabled)
            centerHz = frequencyOverrideHz;
        else if (absoluteFrequency && source->hasFrequencyInformation())
            centerHz = source->centerFrequencyAt(sample);

        PeriodogramTrace trace{
            static_cast<int>(index),
            channels[index].label,
            QColor(channels.size() > 1 ? collectionChannelColorName(index) : "#40c4ff"),
            real ? centerHz : centerHz - rate / 2.0,
            rate / fftSize,
            std::move(power),
            {},
        };
        if (maxHoldCheckBox->isChecked()) {
            const auto previous = std::find_if(
                currentTraces.begin(), currentTraces.end(),
                [&trace](const PeriodogramTrace &old) { return old.channel == trace.channel; });
            if (previous == currentTraces.end()
                || previous->maxHold.size() != trace.power.size()) {
                trace.maxHold = trace.power;
            } else {
                trace.maxHold = previous->maxHold;
                if (accumulateMaxHold) {
                    for (std::size_t bin = 0; bin < trace.power.size(); ++bin)
                        trace.maxHold[bin] = std::max(trace.maxHold[bin], trace.power[bin]);
                }
            }
        }
        traces.push_back(std::move(trace));
    }
    currentTraces = std::move(traces);
    updateSegments();
    plot->update();
}

void PeriodogramPanel::resetMaxHold()
{
    for (auto &trace : currentTraces) {
        if (maxHoldCheckBox->isChecked())
            trace.maxHold = trace.power;
        else
            trace.maxHold.clear();
    }
    plot->update();
}

void PeriodogramPanel::updateTimeLabel()
{
    const quint64 sample = displayedSample();
    timeLabel->setText(sampleRate > 0.0
        ? tr("t = %1 s").arg(sample / sampleRate, 0, 'f', 6)
        : tr("sample %1").arg(sample));
}
