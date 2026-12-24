/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "annotationtimeline.h"

#include <QAbstractItemView>
#include <QColor>
#include <QCheckBox>
#include <QCollator>
#include <QComboBox>
#include <QCompleter>
#include <QLineEdit>
#include <QMap>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QScrollBar>
#include <QGridLayout>
#include <QSettings>
#include <QToolButton>
#include <QContextMenuEvent>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <set>
#include <tuple>

#include "collectionchannelcolor.h"
#include "util.h"

namespace {

constexpr int EntryIndexRole = Qt::UserRole;
constexpr int TimelineLabelWidth = 150;
constexpr int TimelineRightMargin = 12;
constexpr int TimelineRulerHeight = 22;
constexpr int TimelineRowHeight = 25;
constexpr int TimelineMinimumRowHeight = 8;
constexpr int StateTrackHeight = 20;
constexpr int StateTrackCount = 2;
constexpr int AnnotationTableInitialMinimumHeight = 80;
constexpr int AnnotationTablePreferredHeight = 120;

class AnnotationDockResizeHandle : public QWidget
{
public:
    explicit AnnotationDockResizeHandle(QDockWidget *dock, QWidget *parent)
        : QWidget(parent), dock(dock)
    {
        setObjectName(QStringLiteral("annotationDockResizeHandle"));
        setCursor(Qt::SizeVerCursor);
        setFixedHeight(10);
        setToolTip(tr("Drag up or down to resize the entire Annotations pane."));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const int center = height() / 2;
        painter.setPen(QColor(120, 120, 125));
        painter.drawLine(width() / 2 - 28, center - 2,
                         width() / 2 + 28, center - 2);
        painter.drawLine(width() / 2 - 28, center + 2,
                         width() / 2 + 28, center + 2);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) {
            QWidget::mousePressEvent(event);
            return;
        }
        resizing = true;
        pressGlobalY = eventGlobalY(event);
        initialDockHeight = dock->height();
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (!resizing || !(event->buttons() & Qt::LeftButton)) {
            QWidget::mouseMoveEvent(event);
            return;
        }
        auto mainWindow = qobject_cast<QMainWindow *>(dock->window());
        if (mainWindow) {
            const int requestedHeight = std::max(
                dock->minimumSizeHint().height(),
                initialDockHeight + pressGlobalY - eventGlobalY(event));
            mainWindow->resizeDocks({dock}, {requestedHeight}, Qt::Vertical);
        }
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (resizing && event->button() == Qt::LeftButton) {
            resizing = false;
            event->accept();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

private:
    static int eventGlobalY(const QMouseEvent *event)
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        return static_cast<int>(event->globalPosition().y());
#else
        return event->globalPos().y();
#endif
    }

    QDockWidget *dock;
    bool resizing = false;
    int pressGlobalY = 0;
    int initialDockHeight = 0;
};

enum AnnotationTableColumn {
    TimeColumn = 0,
    UtcTimeColumn,
    DeltaTimeColumn,
    DeltaSamplesColumn,
    ChannelColumn,
    EventColumn,
    LabelColumn,
    DurationColumn,
    DurationSamplesColumn,
    FrequencyColumn,
    CommentColumn,
    AnnotationColumnCount,
};

QColor annotationEventColor(const QString &event)
{
    if (event == "calibration")
        return QColor(255, 176, 0);
    if (event == "data_invalid")
        return QColor(205, 80, 80);
    if (event == "tune_transition" || event == "context")
        return QColor(40, 150, 255);
    if (event == "gap")
        return QColor(255, 0, 200);
    return QColor(220, 220, 220);
}

bool isPointEvent(const QString &event)
{
    // Context describes a state that takes effect at sample_start. Although the
    // converter records how long that state remains active, it is more useful in
    // an event timeline as a change marker than as a filled interval.
    return event == "context" || event == "state_event" || event == "pps"
        || event == "navigation";
}

bool isStateInterval(const QString &event)
{
    return event == "data_invalid" || event == "calibration";
}

int stateTrackIndex(const QString &event)
{
    if (event == "data_invalid")
        return 0;
    if (event == "calibration")
        return 1;
    return -1;
}

QString stateTrackLabel(int track)
{
    if (track == 0)
        return QStringLiteral("Valid data");
    if (track == 1)
        return QStringLiteral("Calibration");
    return QStringLiteral("Calibration");
}

QString stateTrackValue(int track)
{
    if (track == 0)
        return QStringLiteral("INVALID");
    if (track == 1)
        return QStringLiteral("ACTIVE");
    return QStringLiteral("ACTIVE");
}

QString formattedTime(quint64 samples, double rate)
{
    if (!(rate > 0.0))
        return QString::number(samples);
    if (samples == 0)
        return QStringLiteral("0 s");
    const double seconds = samples / rate;
    if (seconds >= 1.0)
        return QString::number(seconds, 'f', 6).remove(QRegularExpression("0+$"))
            .remove(QRegularExpression("\\.$")) + " s";
    return QString::fromStdString(formatSIValue(static_cast<float>(seconds))) + "s";
}

QString formattedFrequency(double frequency)
{
    if (!std::isfinite(frequency))
        return {};
    if (frequency == 0.0)
        return QStringLiteral("0 Hz");
    const QString sign = frequency < 0.0 ? QStringLiteral("-") : QString();
    return sign + QString::fromStdString(
        formatSIValue(static_cast<float>(std::abs(frequency)))) + "Hz";
}

}

class AnnotationTimelineOverview : public QWidget
{
public:
    explicit AnnotationTimelineOverview(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setMouseTracking(true);
        setMinimumHeight(TimelineRulerHeight + TimelineRowHeight);
    }

    void setData(const std::vector<AnnotationTimelineEntry> &newEntries,
                 double newSampleRate, quint64 newTotalSamples)
    {
        magnitudes.clear();
        sampleRate = newSampleRate;
        totalSamples = newTotalSamples;
        setEntries(newEntries);
    }

    void setSampleRate(double newSampleRate)
    {
        sampleRate = newSampleRate;
        update();
    }

    void setEntries(const std::vector<AnnotationTimelineEntry> &newEntries)
    {
        entries = newEntries;
        stateTracksVisible = std::any_of(
            entries.begin(), entries.end(), [](const AnnotationTimelineEntry &entry) {
                return isStateInterval(entry.event);
            });
        selectedEntry = -1;
        selectingRange = false;
        resizingRange = false;
        movingRange = false;
        moveWasDragged = false;
        unsetCursor();
        rebuildChannelLabels();
        updateGeometryForChannels();
        update();
    }

    void setSelectedEntry(int index)
    {
        const int bounded = index >= 0 && index < static_cast<int>(entries.size())
            ? index : -1;
        if (selectedEntry == bounded)
            return;
        selectedEntry = bounded;
        update();
    }

    void setMagnitudes(std::vector<AnnotationTimelineMagnitude> newMagnitudes)
    {
        magnitudes = std::move(newMagnitudes);
        rebuildChannelLabels();
        updateGeometryForChannels();
        update();
    }

    void setVisibleRange(quint64 sampleStart, quint64 sampleEnd)
    {
        visibleSampleStart = sampleStart;
        visibleSampleEnd = sampleEnd;
        update();
    }

    void setAnnotationsVisible(bool visible)
    {
        if (annotationsVisible == visible)
            return;
        annotationsVisible = visible;
        hoveredEntry = -1;
        hitRects.clear();
        updateGeometryForChannels();
        update();
    }

    std::function<void(int)> activated;
    std::function<void(quint64)> timeActivated;
    std::function<void(quint64, quint64, int)> rangeActivated;
    std::function<void(quint64, quint64)> rangeMoved;
    std::function<void(int, const QPoint &)> annotationContextMenuRequested;

protected:
    void contextMenuEvent(QContextMenuEvent *event) override
    {
        const int entry = annotationsVisible ? entryAt(event->pos()) : -1;
        if (entry >= 0 && annotationContextMenuRequested) {
            annotationContextMenuRequested(entry, event->globalPos());
            event->accept();
            return;
        }
        QWidget::contextMenuEvent(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(24, 24, 27));
        const int timelineWidth = std::max(
            1, width() - TimelineLabelWidth - TimelineRightMargin);
        const int rowHeight = timelineRowHeight();

        painter.setPen(QColor(150, 150, 155));
        for (int tick = 0; tick <= 4; ++tick) {
            const int x = TimelineLabelWidth + timelineWidth * tick / 4;
            painter.drawLine(x, TimelineRulerHeight - 5, x, height());
            const quint64 sample = totalSamples * tick / 4;
            const QString label = formattedTime(sample, sampleRate);
            if (tick == 4) {
                painter.drawText(QRect(x - 90, 0, 90, TimelineRulerHeight - 3),
                                 Qt::AlignRight | Qt::AlignVCenter, label);
            } else {
                painter.drawText(x + 3, 15, label);
            }
        }

        if (channelLabels.empty() && stateTrackAreaHeight() == 0) {
            painter.setPen(QColor(175, 175, 180));
            painter.drawText(QRect(TimelineLabelWidth, TimelineRulerHeight,
                                   timelineWidth, rowHeight),
                             Qt::AlignCenter, tr("No annotations or magnitude data"));
            hitRects.clear();
            return;
        }

        if (stateTrackAreaHeight() > 0) {
            for (int track = 0; track < StateTrackCount; ++track) {
                const int y = TimelineRulerHeight + track * StateTrackHeight;
                QColor color = annotationEventColor(
                    track == 0 ? QStringLiteral("data_invalid")
                               : QStringLiteral("calibration"));
                color.setAlpha(210);
                painter.setPen(color);
                painter.drawText(QRect(6, y, TimelineLabelWidth - 12,
                                       StateTrackHeight),
                                 Qt::AlignLeft | Qt::AlignVCenter,
                                 stateTrackLabel(track));
                painter.setPen(QColor(70, 70, 75));
                painter.drawLine(TimelineLabelWidth,
                                 y + StateTrackHeight - 2,
                                 width() - TimelineRightMargin,
                                 y + StateTrackHeight - 2);
            }
        }

        for (int channel = 0; channel < static_cast<int>(channelLabels.size()); ++channel) {
            const int y = channelRowsTop() + channel * rowHeight;
            painter.setPen(QColor(collectionChannelColorName(channel)));
            painter.drawText(QRect(6, y, TimelineLabelWidth - 12, rowHeight),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             painter.fontMetrics().elidedText(
                                 channelLabels[channel], Qt::ElideRight,
                                 TimelineLabelWidth - 12));
            painter.setPen(QColor(85, 85, 90));
            painter.drawLine(TimelineLabelWidth, y + rowHeight - 3,
                             width() - TimelineRightMargin,
                             y + rowHeight - 3);
        }

        paintMagnitudes(painter, timelineWidth);

        hitRects.assign(entries.size(), QRect());
        if (totalSamples == 0)
            return;
        if (annotationsVisible) {
            paintStateIntervals(painter, timelineWidth);
            const auto paintEntry = [&](std::size_t index, bool selected) {
                const auto &entry = entries[index];
                if (isStateInterval(entry.event))
                    return;
                const auto timelineX = [timelineWidth, this](quint64 sample) {
                    const quint64 bounded = std::min(sample, totalSamples);
                    return TimelineLabelWidth + static_cast<int>(
                        static_cast<long double>(bounded) * timelineWidth / totalSamples);
                };
                const int x = timelineX(entry.sampleStart);
                const int endX = timelineX(entry.sampleEnd);
                const int y = channelRowsTop()
                    + entry.channel * rowHeight + 4;
                const int markerHeight = rowHeight - 8;
                const QColor color = selected ? QColor(255, 55, 55)
                                              : annotationEventColor(entry.event);
                if (isPointEvent(entry.event)) {
                    // A context change is an instant, not an interval. Use a
                    // cosmetic hairline so hundreds of nearby changes do not
                    // obscure the magnitude overview, while retaining a wide
                    // invisible target for mouse interaction.
                    hitRects[index] = QRect(x - 4, y, 9, markerHeight);
                    QPen markerPen(color);
                    markerPen.setWidth(selected ? 3 : 0);
                    painter.setPen(markerPen);
                    painter.drawLine(x, y, x, y + markerHeight);
                } else {
                    QRect marker(x, y, std::max(5, endX - x), markerHeight);
                    marker.setRight(std::min(marker.right(),
                                             width() - TimelineRightMargin));
                    hitRects[index] = marker;
                    painter.fillRect(marker, color);
                    painter.setPen(selected
                        ? QPen(QColor(255, 225, 225), 2)
                        : QPen(QColor(20, 20, 20), 1));
                    painter.drawRect(marker);
                }
            };
            for (std::size_t index = 0; index < entries.size(); ++index) {
                if (static_cast<int>(index) != selectedEntry)
                    paintEntry(index, false);
            }
            if (selectedEntry >= 0
                && selectedEntry < static_cast<int>(entries.size())) {
                paintEntry(static_cast<std::size_t>(selectedEntry), true);
            }
        }
        // Keep the viewport visible even when dense annotations cover most of
        // the timeline.  It is also the primary interactive target, so paint
        // it above the data and annotation layers.
        paintVisibleRange(painter, timelineWidth);
        paintRangeSelection(painter);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && totalSamples > 0
            && timelineWidth() > 0 && isTimelineX(event->pos().x())) {
            const int handle = visibleRangeHandleAt(event->pos().x());
            selectingRange = true;
            resizingRange = handle != 0;
            movingRange = false;
            moveWasDragged = false;
            if (handle == 1) {
                selectionStartX = sampleToX(visibleSampleEnd);
                rangeAnchor = 2; // Keep the end fixed while moving the left edge.
            } else if (handle == 2) {
                selectionStartX = sampleToX(visibleSampleStart);
                rangeAnchor = 1; // Keep the start fixed while moving the right edge.
            } else if (visibleRangeContains(event->pos())) {
                movingRange = true;
                moveOriginalStart = visibleSampleStart;
                moveOriginalEnd = visibleSampleEnd;
                movePreviewStart = moveOriginalStart;
                movePreviewEnd = moveOriginalEnd;
                selectionStartX = boundedTimelineX(event->pos().x());
            } else {
                selectionStartX = boundedTimelineX(event->pos().x());
                rangeAnchor = 0;
            }
            selectionCurrentX = boundedTimelineX(event->pos().x());
            pressedEntry = resizingRange ? -1 : entryAt(event->pos());
            setCursor(resizingRange ? Qt::SizeHorCursor
                                    : movingRange ? Qt::ClosedHandCursor
                                                  : Qt::CrossCursor);
            event->accept();
            update();
            return;
        }
        QWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (selectingRange) {
            selectionCurrentX = boundedTimelineX(event->pos().x());
            if (movingRange) {
                updateMovedRange();
                if (std::abs(selectionCurrentX - selectionStartX) >= 4)
                    moveWasDragged = true;
                if (moveWasDragged && rangeMoved)
                    rangeMoved(movePreviewStart, movePreviewEnd);
            }
            event->accept();
            update();
            return;
        }
        if (visibleRangeHandleAt(event->pos().x()) != 0)
            setCursor(Qt::SizeHorCursor);
        else if (visibleRangeContains(event->pos()))
            setCursor(Qt::OpenHandCursor);
        else
            unsetCursor();
        int hovered = -1;
        for (int index = static_cast<int>(hitRects.size()) - 1; index >= 0; --index) {
            if (hitRects[index].contains(event->pos())) {
                hovered = index;
                break;
            }
        }
        if (hovered != hoveredEntry) {
            hoveredEntry = hovered;
            if (hovered >= 0) {
                const auto &entry = entries[hovered];
                setToolTip(QString("%1 — %2\n%3")
                    .arg(entry.channelLabel, entry.label, entry.comment));
            } else {
                setToolTip(tr("Magnitude is a coarse, per-channel auto-scaled summary. "
                              "Click to jump, drag to select, or resize a selection by "
                              "dragging either side handle."));
            }
        }
        QWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (!selectingRange || event->button() != Qt::LeftButton) {
            QWidget::mouseReleaseEvent(event);
            return;
        }
        selectionCurrentX = boundedTimelineX(event->pos().x());
        if (movingRange)
            updateMovedRange();
        const int distance = std::abs(selectionCurrentX - selectionStartX);
        const int entry = pressedEntry;
        const bool applyMove = movingRange && (moveWasDragged || distance >= 4);
        const bool applyRange = resizingRange || (!movingRange && distance >= 4);
        if (!resizingRange && !movingRange && applyRange) {
            // A newly drawn range is anchored where the drag began. The nearest
            // supported zoom may not match its width exactly, so retain that
            // edge instead of shifting both ends around the range center.
            rangeAnchor = selectionCurrentX >= selectionStartX ? 1 : 2;
        }
        selectingRange = false;
        resizingRange = false;
        movingRange = false;
        moveWasDragged = false;
        pressedEntry = -1;

        if (applyMove) {
            setSelectedEntry(-1);
            if (rangeMoved && movePreviewEnd > movePreviewStart)
                rangeMoved(movePreviewStart, movePreviewEnd);
        } else if (applyRange) {
            setSelectedEntry(-1);
            quint64 start = sampleAtX(std::min(selectionStartX, selectionCurrentX));
            quint64 end = sampleAtX(std::max(selectionStartX, selectionCurrentX));
            if (end <= start)
                end = std::min(totalSamples, start + 1);
            if (rangeActivated && end > start)
                rangeActivated(start, end, rangeAnchor);
        } else if (entry >= 0) {
            if (activated)
                activated(entry);
        } else if (timeActivated) {
            setSelectedEntry(-1);
            timeActivated(sampleAtX(selectionCurrentX));
        }
        if (visibleRangeHandleAt(event->pos().x()) != 0)
            setCursor(Qt::SizeHorCursor);
        else if (visibleRangeContains(event->pos()))
            setCursor(Qt::OpenHandCursor);
        else
            unsetCursor();
        update();
        event->accept();
    }

private:
    int stateTrackAreaHeight() const
    {
        return stateTracksVisible && annotationsVisible
            ? StateTrackCount * StateTrackHeight : 0;
    }

    int channelRowsTop() const
    {
        return TimelineRulerHeight + stateTrackAreaHeight();
    }

    int contentHeight() const
    {
        return stateTrackAreaHeight()
            + std::max(1, static_cast<int>(channelLabels.size()))
                * timelineRowHeight();
    }

    void paintStateIntervals(QPainter &painter, int timelineWidth)
    {
        if (!stateTracksVisible || !annotationsVisible || totalSamples == 0)
            return;
        using StateKey = std::tuple<QString, quint64, quint64>;
        std::set<StateKey> painted;
        for (std::size_t index = 0; index < entries.size(); ++index) {
            const auto &entry = entries[index];
            const int track = stateTrackIndex(entry.event);
            if (track < 0)
                continue;
            const StateKey key(entry.event, entry.sampleStart, entry.sampleEnd);
            if (!painted.insert(key).second)
                continue;

            bool selected = false;
            std::vector<std::size_t> duplicates;
            for (std::size_t candidate = 0; candidate < entries.size(); ++candidate) {
                const auto &other = entries[candidate];
                if (other.event == entry.event
                    && other.sampleStart == entry.sampleStart
                    && other.sampleEnd == entry.sampleEnd) {
                    duplicates.push_back(candidate);
                    selected = selected
                        || static_cast<int>(candidate) == selectedEntry;
                }
            }
            const auto timelineX = [timelineWidth, this](quint64 sample) {
                const quint64 bounded = std::min(sample, totalSamples);
                return TimelineLabelWidth + static_cast<int>(
                    static_cast<long double>(bounded) * timelineWidth
                    / totalSamples);
            };
            const int x = timelineX(entry.sampleStart);
            const int endX = timelineX(entry.sampleEnd);
            QRect bar(x, TimelineRulerHeight + track * StateTrackHeight + 3,
                      std::max(3, endX - x), StateTrackHeight - 6);
            bar.setRight(std::min(bar.right(),
                                  width() - TimelineRightMargin));
            for (std::size_t duplicate : duplicates)
                hitRects[duplicate] = bar.adjusted(-2, -2, 2, 2);

            QColor color = annotationEventColor(entry.event);
            color.setAlpha(selected ? 230 : 175);
            painter.fillRect(bar, color);
            painter.setPen(selected
                ? QPen(QColor(255, 55, 55), 3)
                : QPen(QColor(225, 225, 230), 1));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(bar);
            const QString value = stateTrackValue(track);
            if (bar.width() > painter.fontMetrics().horizontalAdvance(value) + 8) {
                painter.setPen(QColor(15, 15, 18));
                painter.drawText(bar.adjusted(4, 0, -3, 0),
                                 Qt::AlignLeft | Qt::AlignVCenter, value);
            }
        }
    }

    void rebuildChannelLabels()
    {
        channelLabels.clear();
        for (const auto &entry : entries) {
            if (entry.channel >= static_cast<int>(channelLabels.size()))
                channelLabels.resize(entry.channel + 1);
            if (channelLabels[entry.channel].isEmpty())
                channelLabels[entry.channel] = entry.channelLabel;
        }
        for (const auto &magnitude : magnitudes) {
            if (magnitude.channel >= static_cast<int>(channelLabels.size()))
                channelLabels.resize(magnitude.channel + 1);
            if (channelLabels[magnitude.channel].isEmpty())
                channelLabels[magnitude.channel] = magnitude.channelLabel;
        }
    }

    void updateGeometryForChannels()
    {
        setMinimumHeight(TimelineRulerHeight
                         + stateTrackAreaHeight()
                         + std::max(1, static_cast<int>(channelLabels.size()))
                             * TimelineMinimumRowHeight + 4);
        updateGeometry();
    }

    int timelineRowHeight() const
    {
        const int rowCount = std::max(1, static_cast<int>(channelLabels.size()));
        const int available = std::max(
            0, height() - TimelineRulerHeight - stateTrackAreaHeight() - 4);
        return std::max(TimelineMinimumRowHeight, available / rowCount);
    }

    void paintMagnitudes(QPainter &painter, int timelineWidth)
    {
        const int rowHeight = timelineRowHeight();
        for (const auto &series : magnitudes) {
            if (series.channel < 0 || series.powerDb.empty())
                continue;
            std::vector<float> finite;
            finite.reserve(series.powerDb.size());
            for (float value : series.powerDb) {
                if (std::isfinite(value))
                    finite.push_back(value);
            }
            if (finite.empty())
                continue;
            std::sort(finite.begin(), finite.end());
            const float floor = finite[finite.size() / 10];
            const float ceiling = std::max(
                finite[finite.size() * 99 / 100], floor + 12.0f);
            const int rowTop = channelRowsTop() + series.channel * rowHeight;
            const int baseline = rowTop + rowHeight - 3;
            const int amplitudeHeight = rowHeight - 7;
            QColor color(collectionChannelColorName(series.channel));
            const double binWidth = static_cast<double>(timelineWidth)
                / series.powerDb.size();
            QPolygonF line;
            const auto paintSegment = [&]() {
                if (line.isEmpty())
                    return;
                const double left = std::max<double>(
                    TimelineLabelWidth, line.first().x() - binWidth / 2.0);
                const double right = std::min<double>(
                    TimelineLabelWidth + timelineWidth,
                    line.last().x() + binWidth / 2.0);
                QPolygonF area;
                area << QPointF(left, baseline);
                area << line;
                area << QPointF(right, baseline);
                QColor fill = color;
                fill.setAlpha(65);
                painter.setPen(Qt::NoPen);
                painter.setBrush(fill);
                painter.drawPolygon(area);
                QColor stroke = color;
                stroke.setAlpha(190);
                painter.setPen(QPen(stroke, 1));
                painter.setBrush(Qt::NoBrush);
                if (line.size() == 1)
                    painter.drawPoint(line.first());
                else
                    painter.drawPolyline(line);
                line.clear();
            };
            for (std::size_t index = 0; index < series.powerDb.size(); ++index) {
                const float value = series.powerDb[index];
                if (!std::isfinite(value)) {
                    paintSegment();
                    continue;
                }
                const float level = clamp(
                    (value - floor) / (ceiling - floor), 0.0f, 1.0f);
                const double x = TimelineLabelWidth
                    + (static_cast<double>(index) + 0.5) * binWidth;
                line << QPointF(x, baseline - level * amplitudeHeight);
            }
            paintSegment();
        }
    }

    void paintVisibleRange(QPainter &painter, int timelineWidth)
    {
        const quint64 rangeStart = movingRange ? movePreviewStart : visibleSampleStart;
        const quint64 rangeEnd = movingRange ? movePreviewEnd : visibleSampleEnd;
        if (totalSamples == 0 || rangeEnd <= rangeStart)
            return;
        const quint64 start = std::min(rangeStart, totalSamples);
        const quint64 end = std::min(rangeEnd, totalSamples);
        if (end <= start)
            return;
        const double x = TimelineLabelWidth
            + static_cast<long double>(start) * timelineWidth / totalSamples;
        const double endX = TimelineLabelWidth
            + static_cast<long double>(end) * timelineWidth / totalSamples;
        QRectF box(x, TimelineRulerHeight + 1,
                   std::max(2.0, endX - x),
                   contentHeight() - 2);
        QColor fill(255, 255, 255, 20);
        painter.fillRect(box, fill);
        painter.setPen(QPen(QColor(245, 245, 250, 210), 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(box.adjusted(1, 1, -1, -1));

        const int handleHeight = std::min(14, static_cast<int>(box.height()) - 2);
        const int handleY = static_cast<int>(box.center().y()) - handleHeight / 2;
        painter.setPen(QPen(QColor(65, 65, 70), 1));
        painter.setBrush(QColor(245, 245, 250));
        painter.drawRect(QRect(static_cast<int>(x) - 3, handleY, 7, handleHeight));
        painter.drawRect(QRect(static_cast<int>(endX) - 3, handleY, 7, handleHeight));
    }

    void paintRangeSelection(QPainter &painter)
    {
        if (!selectingRange || movingRange)
            return;
        const int left = std::min(selectionStartX, selectionCurrentX);
        const int right = std::max(selectionStartX, selectionCurrentX);
        QRect selection(left, TimelineRulerHeight + 1,
                        std::max(1, right - left),
                        contentHeight() - 2);
        painter.fillRect(selection, QColor(255, 176, 0, 45));
        painter.setPen(QPen(QColor(255, 190, 35), 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(selection.adjusted(1, 1, -1, -1));

        const int handleHeight = std::min(14, selection.height() - 2);
        const int handleY = selection.center().y() - handleHeight / 2;
        painter.setPen(QPen(QColor(90, 55, 0), 1));
        painter.setBrush(QColor(255, 190, 35));
        painter.drawRect(QRect(left - 3, handleY, 7, handleHeight));
        painter.drawRect(QRect(right - 3, handleY, 7, handleHeight));
    }

    int timelineWidth() const
    {
        return width() - TimelineLabelWidth - TimelineRightMargin;
    }

    bool isTimelineX(int x) const
    {
        return x >= TimelineLabelWidth && x <= width() - TimelineRightMargin;
    }

    int boundedTimelineX(int x) const
    {
        return clamp(x, TimelineLabelWidth, width() - TimelineRightMargin);
    }

    quint64 sampleAtX(int x) const
    {
        if (totalSamples == 0 || timelineWidth() <= 0)
            return 0;
        const int relativeX = boundedTimelineX(x) - TimelineLabelWidth;
        return std::min(totalSamples, static_cast<quint64>(std::llround(
            static_cast<long double>(relativeX) * totalSamples / timelineWidth())));
    }

    int sampleToX(quint64 sample) const
    {
        if (totalSamples == 0 || timelineWidth() <= 0)
            return TimelineLabelWidth;
        const quint64 bounded = std::min(sample, totalSamples);
        return TimelineLabelWidth + static_cast<int>(
            static_cast<long double>(bounded) * timelineWidth() / totalSamples);
    }

    int visibleRangeHandleAt(int x) const
    {
        if (visibleSampleEnd <= visibleSampleStart || selectingRange)
            return 0;
        const int left = sampleToX(visibleSampleStart);
        const int right = sampleToX(visibleSampleEnd);
        const int leftDistance = std::abs(x - left);
        const int rightDistance = std::abs(x - right);
        constexpr int GrabDistance = 7;
        if (leftDistance <= GrabDistance && leftDistance <= rightDistance)
            return 1;
        if (rightDistance <= GrabDistance)
            return 2;
        return 0;
    }

    bool visibleRangeContains(const QPoint &position) const
    {
        if (visibleSampleEnd <= visibleSampleStart)
            return false;
        return position.x() > sampleToX(visibleSampleStart) + 7
            && position.x() < sampleToX(visibleSampleEnd) - 7
            && position.y() >= TimelineRulerHeight + 1
            && position.y() <= TimelineRulerHeight
                + contentHeight() - 1;
    }

    void updateMovedRange()
    {
        const quint64 span = moveOriginalEnd > moveOriginalStart
            ? moveOriginalEnd - moveOriginalStart : 0;
        const quint64 maximumStart = totalSamples > span ? totalSamples - span : 0;
        const quint64 pressSample = sampleAtX(selectionStartX);
        const quint64 currentSample = sampleAtX(selectionCurrentX);
        if (currentSample >= pressSample) {
            const quint64 delta = currentSample - pressSample;
            movePreviewStart = delta >= maximumStart - std::min(moveOriginalStart,
                                                                 maximumStart)
                ? maximumStart : moveOriginalStart + delta;
        } else {
            const quint64 delta = pressSample - currentSample;
            movePreviewStart = delta >= moveOriginalStart
                ? 0 : moveOriginalStart - delta;
        }
        movePreviewEnd = std::min(totalSamples, movePreviewStart + span);
    }

    int entryAt(const QPoint &position) const
    {
        for (int index = static_cast<int>(hitRects.size()) - 1; index >= 0; --index) {
            if (hitRects[index].contains(position))
                return index;
        }
        return -1;
    }

    std::vector<AnnotationTimelineEntry> entries;
    std::vector<AnnotationTimelineMagnitude> magnitudes;
    std::vector<QString> channelLabels;
    std::vector<QRect> hitRects;
    bool annotationsVisible = true;
    bool stateTracksVisible = false;
    double sampleRate = 0.0;
    quint64 totalSamples = 0;
    quint64 visibleSampleStart = 0;
    quint64 visibleSampleEnd = 0;
    int hoveredEntry = -1;
    int selectedEntry = -1;
    bool selectingRange = false;
    bool resizingRange = false;
    bool movingRange = false;
    bool moveWasDragged = false;
    int rangeAnchor = 0;
    int selectionStartX = 0;
    int selectionCurrentX = 0;
    quint64 moveOriginalStart = 0;
    quint64 moveOriginalEnd = 0;
    quint64 movePreviewStart = 0;
    quint64 movePreviewEnd = 0;
    int pressedEntry = -1;
};

// Packet filters feed the same index sets as the timeline's context menu.
class PacketFilterBar : public QWidget
{
    using Entry = AnnotationTimelineEntry;
    struct Field {
        QString Entry::*member;
        QComboBox *box;
        QString match;
        bool exact = false;
    };
    std::vector<Field> fields;
    QGridLayout *grid;
    bool available = false;
    bool expanded = true;
    QWidget *addresses;
    bool declared = false;
    bool wrapped = true;
    QScrollArea *protocolArea;
    QHBoxLayout *protocolRow;
    QMap<QString, QCheckBox *> protocols;
    std::function<void()> filtersChanged;
    QSet<QString> excluded;
    QTimer debounce;

    void updateProtocols(const std::vector<Entry> &entries)
    {
        QSet<QString> present;
        for (const auto &entry : entries)
            present.insert(entry.protocol);
        // The empty key denotes annotations without a declared protocol.
        excluded.intersect(present);
        for (auto it = protocols.begin(); it != protocols.end();) {
            if (!present.contains(it.key())) {
                delete it.value();
                it = protocols.erase(it);
            } else {
                ++it;
            }
        }
        auto names = present.values();
        std::sort(names.begin(), names.end());
        for (const auto &name : names) {
            if (protocols.contains(name))
                continue;
            const QString label = name.isEmpty() ? tr("Other") : name;
            auto check = new QCheckBox(QString(label).replace('&', "&&"), protocolArea->widget());
            check->setChecked(true);
            protocols.insert(name, check);
            protocolRow->addWidget(check);
            connect(check, &QCheckBox::toggled, this, [this, name](bool on) {
                if (on)
                    excluded.remove(name);
                else
                    excluded.insert(name);
                filtersChanged();
            });
        }
        declared = present.size() > 1 || (!present.empty() && !present.contains(QString()));
        updateControls();
    }

    void updateControls()
    {
        protocolArea->setVisible(declared);
        auto channel = fields.front().box;
        const bool hasChannel = channel->count() > 1;
        channel->setVisible(hasChannel);
        const bool hasIds = std::any_of(fields.begin() + 1, fields.end(),
            [](const Field &field) { return field.box->count() > 1; });
        addresses->setVisible(hasIds);
        available = declared || hasChannel || hasIds;
        setVisible(expanded && available);
        arrange();
    }

    void arrange()
    {
        // Keep the RF and protocol controls beside navigation. Let the four
        // searches use the full next row when they would crowd out the labels.
        const int protocolWidth = std::min(480, protocolRow->minimumSize().width());
        const int inputs = std::count_if(fields.begin() + 1, fields.end(),
            [](const Field &field) { return field.box->count() > 1; });
        const int needed = 20 + (declared ? protocolWidth : 0)
            + (fields.front().box->isHidden() ? 0 : 140) + inputs * 92;
        const bool wrap = width() < needed;
        if (wrap != wrapped) {
            grid->removeWidget(addresses);
            if (wrap)
                grid->addWidget(addresses, 1, 0, 1, 3);
            else
                grid->addWidget(addresses, 0, 2);
            wrapped = wrap;
            updateGeometry();
        }
        const bool inlineIds = !wrapped && !addresses->isHidden();
        grid->setColumnStretch(0, 1);
        grid->setColumnStretch(2, inlineIds ? 1 : 0);
        protocolArea->setMaximumWidth(inlineIds ? protocolWidth : QWIDGETSIZE_MAX);
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        arrange();
    }

public:
    PacketFilterBar(QWidget *parent, std::function<void()> changed)
        : QWidget(parent), filtersChanged(changed)
    {
        grid = new QGridLayout(this);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setSpacing(3);
        addresses = new QWidget(this);
        addresses->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        auto ids = new QHBoxLayout(addresses);
        ids->setContentsMargins(0, 0, 0, 0);
        ids->setSpacing(3);
        grid->addWidget(addresses, 1, 0, 1, 3);
        // An arbitrary number of protocols must not force the dock wider.
        protocolArea = new QScrollArea(this);
        protocolArea->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        protocolArea->setFrameShape(QFrame::NoFrame);
        protocolArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        protocolArea->setWidgetResizable(true);
        auto strip = new QWidget;
        protocolRow = new QHBoxLayout(strip);
        protocolRow->setSpacing(4);
        protocolRow->setContentsMargins(0, 0, 0, 0);
        protocolRow->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        protocolRow->setSizeConstraint(QLayout::SetMinimumSize);
        protocolArea->setWidget(strip);
        const int height = QCheckBox("X").sizeHint().height();
        protocolArea->setFixedHeight(height);
        auto bar = protocolArea->horizontalScrollBar();
        connect(bar, &QScrollBar::rangeChanged, this, [this, height, bar](int lo, int hi) {
            protocolArea->setFixedHeight(height + (hi > lo ? bar->sizeHint().height() : 0));
        });
        grid->addWidget(protocolArea, 0, 0);
        debounce.setSingleShot(true);
        debounce.setInterval(180);
        connect(&debounce, &QTimer::timeout, this, changed);
        auto add = [&](QString title, QString id, QString Entry::*member, bool search) {
            auto box = new QComboBox(this);
            box->setObjectName(id);
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            box->setMinimumContentsLength(search ? 10 : 12);
            box->setMinimumWidth(search ? 60 : 100);
            box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            box->setToolTip(tr("Counts are distinct packet start times across all streams, before filtering."));
            if (search) {
                box->setEditable(true);
                box->setInsertPolicy(QComboBox::NoInsert);
                box->setCompleter(nullptr);
                box->lineEdit()->setClearButtonEnabled(true);
                box->lineEdit()->setPlaceholderText(title);
                ids->addWidget(box);
            } else {
                box->setMaximumWidth(125);
                grid->addWidget(box, 0, 1);
            }
            box->addItem(title, QString());
            fields.push_back({member, box, {}, false});
            const size_t index = fields.size() - 1;
            connect(box, QOverload<int>::of(&QComboBox::activated), this,
                    [this, index, changed](int row) {
                auto &field = fields[index];
                field.match = field.box->itemData(row).toString();
                field.exact = true;
                if (row == 0 && field.box->isEditable())
                    field.box->clearEditText();
                debounce.stop();
                changed();
            });
            if (search) {
                connect(box->lineEdit(), &QLineEdit::textEdited, this,
                        [this, index](const QString &text) {
                    auto &field = fields[index];
                    field.match = text.trimmed();
                    field.exact = false;
                    debounce.start();
                });
                // Offer substring matches, including suffixes of long addresses.
                auto completer = new QCompleter(box->model(), box);
                completer->setCaseSensitivity(Qt::CaseInsensitive);
                completer->setFilterMode(Qt::MatchContains);
                box->setCompleter(completer);
            }
        };
        add(tr("RF channel"), "packetChannel", &Entry::rfChannel, false);
        add(tr("TX ID"), "packetTx", &Entry::transmitterId, true);
        add(tr("RX ID"), "packetRx", &Entry::receiverId, true);
        add(tr("Advertiser"), "packetAdvertiser", &Entry::advertiser, true);
        add(tr("Link AA"), "packetAA", &Entry::accessAddress, true);
        hide();
    }

    bool hasControls() const { return available; }

    void setExpanded(bool show)
    {
        expanded = show;
        setVisible(expanded && available);
    }

    void populate(const std::vector<Entry> &entries, bool keepFilters = false)
    {
        if (keepFilters) {
            // Manual edits can add or remove the last unclassified annotation.
            updateProtocols(entries);
            return;
        }
        reset();
        for (auto &field : fields) {
            QMap<QString, QSet<quint64>> times;
            for (const auto &entry : entries) {
                const auto &value = entry.*field.member;
                if (!value.isEmpty())
                    times[value].insert(entry.sampleStart);
            }
            auto box = field.box;
            const QString title = box->itemText(0);
            box->clear();
            box->addItem(title, QString());
            auto keys = times.keys();
            if (box->isEditable()) {
                std::stable_sort(keys.begin(), keys.end(), [&](const QString &a, const QString &b) {
                    return times.value(a).size() > times.value(b).size();
                });
            } else {
                QCollator collator;
                collator.setNumericMode(true);
                std::sort(keys.begin(), keys.end(), collator);
            }
            for (const auto &key : keys)
                box->addItem(QStringLiteral("%1 (%2)").arg(key).arg(times.value(key).size()), key);
            if (box->isEditable())
                box->clearEditText();
            box->setVisible(!keys.empty());
        }
        updateProtocols(entries);
    }

    void reset()
    {
        debounce.stop();
        excluded.clear();
        for (auto check : protocols) {
            QSignalBlocker blocker(check);
            check->setChecked(true);
        }
        for (auto &field : fields) {
            field.match.clear();
            field.box->setCurrentIndex(0);
            if (field.box->isEditable())
                field.box->clearEditText();
        }
    }

    int count() const
    {
        int n = excluded.size();
        for (const auto &field : fields)
            n += !field.match.isEmpty();
        return n;
    }

    bool matches(const Entry &entry) const
    {
        if (!excluded.empty() && excluded.contains(entry.protocol))
            return false;
        for (const auto &field : fields) {
            if (field.match.isEmpty())
                continue;
            const QString &value = entry.*field.member;
            if (field.exact ? value != field.match : !value.contains(field.match, Qt::CaseInsensitive))
                return false;
        }
        return true;
    }
};

AnnotationTimeline::AnnotationTimeline(const QString &title, QWidget *parent)
    : QDockWidget(title, parent)
{
    setAllowedAreas(Qt::TopDockWidgetArea | Qt::BottomDockWidgetArea);
    setFeatures(QDockWidget::DockWidgetClosable
                | QDockWidget::DockWidgetMovable
                | QDockWidget::DockWidgetFloatable);

    auto contents = new QWidget(this);
    auto layout = new QVBoxLayout(contents);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);

    dockResizeHandle = new AnnotationDockResizeHandle(this, contents);
    layout->addWidget(dockResizeHandle);

    connect(this, &QDockWidget::topLevelChanged, this,
            [this](bool floating) {
                dockResizeHandle->setVisible(!floating);
                if (!floating)
                    return;

                // A floating QDockWidget is normally a Qt::Tool window. On
                // macOS, maximizing that child tool can retain its narrow dock
                // geometry and pin it above the parent window. Promote it to a
                // normal top-level window so minimize/maximize and independent
                // placement behave like a regular application window.
                Qt::WindowFlags flags = windowFlags();
                flags &= ~Qt::WindowType_Mask;
                flags |= Qt::Window
                    | Qt::WindowTitleHint
                    | Qt::WindowSystemMenuHint
                    | Qt::WindowMinMaxButtonsHint
                    | Qt::WindowCloseButtonHint;
                if (flags != windowFlags()) {
                    setWindowFlags(flags);
                    show();
                }
            });

    packetFilters = new PacketFilterBar(contents, [this] { rebuildFilteredAnnotations(false); });
    layout->addWidget(packetFilters);
    overview = new AnnotationTimelineOverview(contents);
    overview->setObjectName(QStringLiteral("annotationTimelineOverview"));

    // Keep navigation in the ruler's unused corner. Collapsing the filters
    // then removes the entire toolbar, even at single-row widths.
    auto controls = new QWidget(overview);
    controls->setGeometry(0, 0, TimelineLabelWidth - 3, TimelineRulerHeight);
    controls->setStyleSheet(QStringLiteral(
        "QToolButton, QPushButton { background: #30343b; color: white; border: 0; border-radius: 3px; }"
        "QToolButton:hover, QPushButton:hover { background: #485564; }"
        "QPushButton:disabled { color: #90959c; }"));
    auto buttons = new QHBoxLayout(controls);
    buttons->setContentsMargins(1, 1, 1, 1);
    buttons->setSpacing(2);
    filterToggle = new QToolButton(controls);
    filterToggle->setObjectName("toggleAnnotationFilters");
    filterToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    filterToggle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    filterToggle->setCheckable(true);
    filterToggle->setChecked(QSettings().value("AnnotationFiltersExpanded", true).toBool());
    packetFilters->setExpanded(filterToggle->isChecked());
    buttons->addWidget(filterToggle, 1);
    clearFiltersButton = new QPushButton(QStringLiteral("×"), controls);
    clearFiltersButton->setObjectName(QStringLiteral("clearAnnotationFiltersButton"));
    clearFiltersButton->setAccessibleName(tr("Clear filters"));
    clearFiltersButton->setToolTip(tr("Clear filters"));
    connect(clearFiltersButton, &QPushButton::clicked, this, &AnnotationTimeline::clearAnnotationFilters);
    nextAnnotationButton = new QPushButton(QStringLiteral("▶"), controls);
    nextAnnotationButton->setObjectName(QStringLiteral("nextAnnotationButton"));
    nextAnnotationButton->setAccessibleName(tr("Next annotation"));
    nextAnnotationButton->setToolTip(tr("Next annotation"));
    connect(nextAnnotationButton, &QPushButton::clicked, this, &AnnotationTimeline::activateNextAnnotation);
    for (auto button : {clearFiltersButton, nextAnnotationButton}) {
        button->setFixedSize(24, TimelineRulerHeight - 2);
        buttons->addWidget(button);
    }
    connect(filterToggle, &QToolButton::toggled, this, [this](bool expanded) {
        QSettings().setValue("AnnotationFiltersExpanded", expanded);
        const int previousHeight = height();
        const int barHeight = packetFilters->height() + widget()->layout()->spacing();
        packetFilters->setExpanded(expanded);
        updateFilterToggle();
        if (!isVisible() || !packetFilters->hasControls())
            return;
        widget()->layout()->activate();
        const int delta = expanded ? packetFilters->sizeHint().height() + widget()->layout()->spacing()
                                   : -barHeight;
        if (!isFloating()) {
            if (auto owner = qobject_cast<QMainWindow *>(window()))
                owner->resizeDocks({this}, {std::max(1, previousHeight + delta)}, Qt::Vertical);
        }
    });

    overview->activated = [this](int index) { activateEntry(index); };
    overview->timeActivated = [this](quint64 sample) { emit timeActivated(sample); };
    overview->rangeActivated = [this](quint64 start, quint64 end, int anchor) {
        emit timeRangeActivated(start, end, anchor);
    };
    overview->rangeMoved = [this](quint64 start, quint64 end) {
        emit timeRangeMoved(start, end);
    };
    overview->annotationContextMenuRequested =
        [this](int index, const QPoint &globalPosition) {
            showAnnotationFilterMenu(index, globalPosition);
        };

    table = new QTreeWidget(contents);
    table->setColumnCount(AnnotationColumnCount);
    table->setHeaderLabels({tr("Time"), tr("UTC Time"), tr("Δ Time"), tr("Δ Samples"),
                            tr("Channel"), tr("Event"), tr("Label"),
                            tr("Duration"), tr("Duration Samples"),
                            tr("Frequency"), tr("Comment")});
    table->setRootIsDecorated(false);
    table->setAlternatingRowColors(true);
    table->setUniformRowHeights(true);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    // QAbstractScrollArea has a comparatively large minimumSizeHint. Ignore
    // that hint vertically so the user can trade table rows for overview
    // height with the splitter; the initial allocation still keeps it visible.
    table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    auto header = table->header();
    header->setSectionResizeMode(QHeaderView::Interactive);
    header->setMinimumSectionSize(45);
    header->setStretchLastSection(false);
    header->setSectionsClickable(true);
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    header->setSortIndicatorShown(true);
    header->setSortIndicator(TimeColumn, Qt::AscendingOrder);
    header->resizeSection(TimeColumn, 70);
    header->resizeSection(UtcTimeColumn, 175);
    header->resizeSection(DeltaTimeColumn, 70);
    header->resizeSection(DeltaSamplesColumn, 90);
    header->resizeSection(ChannelColumn, 155);
    header->resizeSection(EventColumn, 105);
    header->resizeSection(LabelColumn, 210);
    header->resizeSection(DurationColumn, 80);
    header->resizeSection(DurationSamplesColumn, 120);
    header->resizeSection(FrequencyColumn, 105);
    header->resizeSection(CommentColumn, 255);
    connect(table, &QTreeWidget::itemClicked,
            this, &AnnotationTimeline::tableItemClicked);
    connect(header, &QHeaderView::sectionClicked,
            this, &AnnotationTimeline::sortTableByColumn);
    connect(header, &QWidget::customContextMenuRequested,
            this, [this, header](const QPoint &position) {
                showAnnotationColumnMenu(
                    header->logicalIndexAt(position), header->mapToGlobal(position));
            });
    connect(table, &QWidget::customContextMenuRequested,
            this, [this](const QPoint &position) {
                auto item = table->itemAt(position);
                if (!item)
                    return;
                const QVariant entryIndex = item->data(TimeColumn, EntryIndexRole);
                if (!entryIndex.isValid())
                    return;
                table->setCurrentItem(item);
                showAnnotationFilterMenu(
                    entryIndex.toInt(), table->viewport()->mapToGlobal(position));
            });

    splitter = new QSplitter(Qt::Vertical, contents);
    splitter->setObjectName(QStringLiteral("annotationTimelineSplitter"));
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(6);
    splitter->addWidget(overview);
    splitter->addWidget(table);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({overview->minimumHeight(),
                        AnnotationTablePreferredHeight});
    layout->addWidget(splitter, 1);

    contents->setLayout(layout);
    setWidget(contents);
    setAnnotations({}, 0.0, 0);
}

int AnnotationTimeline::hiddenFilterHeight() const
{
    if (filterToggle->isChecked() || !packetFilters->hasControls())
        return 0;
    return packetFilters->sizeHint().height() + widget()->layout()->spacing();
}

void AnnotationTimeline::updateFilterToggle()
{
    filterToggle->setVisible(packetFilters->hasControls());
    filterToggle->setArrowType(filterToggle->isChecked() ? Qt::DownArrow : Qt::RightArrow);
    filterToggle->setToolTip(filterToggle->isChecked() ? tr("Hide filters without clearing them")
                                                       : tr("Show filters"));
    const int count = activeFilterCount();
    filterToggle->setText(count ? tr("Filters (%1)").arg(count) : tr("Filters"));
}

bool AnnotationTimeline::event(QEvent *event)
{
    if (isFloating()
        && (event->type() == QEvent::MouseButtonDblClick
            || event->type() == QEvent::NonClientAreaMouseButtonDblClick)) {
        auto mouseEvent = static_cast<QMouseEvent *>(event);
        if (mouseEvent->button() == Qt::LeftButton) {
            // QDockWidget normally treats a title-bar double-click as a request
            // to redock. Once Annotations is an independent window, use the
            // conventional window behavior instead.
            if (isMaximized())
                showNormal();
            else
                showMaximized();
            event->accept();
            return true;
        }
    }
    return QDockWidget::event(event);
}

quint64 AnnotationTimeline::setAnnotations(
    std::vector<AnnotationTimelineEntry> newEntries,
    double newSampleRate, quint64 newTotalSamples)
{
    std::stable_sort(newEntries.begin(), newEntries.end(),
        [](const AnnotationTimelineEntry &left, const AnnotationTimelineEntry &right) {
            if (left.sampleStart != right.sampleStart)
                return left.sampleStart < right.sampleStart;
            return left.channel < right.channel;
        });
    allEntries = std::move(newEntries);
    packetFilters->populate(allEntries);
    hiddenEvents.clear();
    hiddenLabels.clear();
    hiddenChannels.clear();
    shownEvents.clear();
    shownLabels.clear();
    shownChannels.clear();
    hiddenFrequencies.clear();
    shownFrequencies.clear();
    sampleRate = newSampleRate;
    totalSamples = newTotalSamples;
    rebuildFilteredAnnotations(true);
    return ++magnitudeGeneration;
}

void AnnotationTimeline::replaceAnnotations(std::vector<AnnotationTimelineEntry> newEntries)
{
    std::stable_sort(newEntries.begin(), newEntries.end(),
        [](const AnnotationTimelineEntry &left, const AnnotationTimelineEntry &right) {
            if (left.sampleStart != right.sampleStart)
                return left.sampleStart < right.sampleStart;
            return left.channel < right.channel;
        });
    allEntries = std::move(newEntries);
    packetFilters->populate(allEntries, true);
    rebuildFilteredAnnotations(false);
}

void AnnotationTimeline::setSampleRate(double newSampleRate)
{
    if (sampleRate == newSampleRate)
        return;
    sampleRate = newSampleRate;
    // Update rows in place to preserve selection, sorting, filters, and scroll
    // position. Sample coordinates and recorded UTC timestamps stay unchanged.
    for (int row = 0; row < table->topLevelItemCount(); ++row) {
        auto item = table->topLevelItem(row);
        const QVariant entryIndex = item->data(TimeColumn, EntryIndexRole);
        if (!entryIndex.isValid())
            continue;
        const int index = entryIndex.toInt();
        const auto &entry = entries[index];
        const quint64 duration = entry.sampleEnd > entry.sampleStart
            ? entry.sampleEnd - entry.sampleStart : 0;
        item->setText(TimeColumn, formattedTime(entry.sampleStart, sampleRate));
        item->setText(DeltaTimeColumn, index == 0 ? QString() : formattedTime(
            entry.sampleStart - entries[index - 1].sampleStart, sampleRate));
        item->setText(DurationColumn, isPointEvent(entry.event)
            ? QString() : formattedTime(duration, sampleRate));
    }
    // Avoid setData(), which would discard magnitude data and selection.
    overview->setSampleRate(sampleRate);
}

void AnnotationTimeline::rebuildTable()
{
    table->clear();
    // Keep the overview useful for magnitude navigation even when a recording
    // has no annotations, but do not spend dock space on an empty detail table
    // or its navigation buttons.
    const bool tableWasVisible = table->isVisible();
    const bool tableHasEntries = !allEntries.empty();
    table->setVisible(tableHasEntries);
    nextAnnotationButton->setVisible(tableHasEntries);
    clearFiltersButton->setVisible(tableHasEntries);
    if (tableHasEntries && !tableWasVisible) {
        // A hidden QSplitter child retains a zero-sized allocation on some Qt
        // platforms. Restore a useful table share after loading annotations;
        // doing this on the next event-loop pass lets dock layout settle first.
        QTimer::singleShot(0, this, [this]() {
            const QList<int> sizes = splitter->sizes();
            const int available = std::accumulate(sizes.begin(), sizes.end(), 0);
            if (available <= 0)
                return;
            const int tableHeight = std::min(
                AnnotationTablePreferredHeight,
                std::max(AnnotationTableInitialMinimumHeight,
                         available - overview->minimumHeight()));
            splitter->setSizes({std::max(overview->minimumHeight(),
                                         available - tableHeight),
                                tableHeight});
        });
    }
    std::vector<int> rowOrder(entries.size());
    for (std::size_t index = 0; index < entries.size(); ++index)
        rowOrder[index] = static_cast<int>(index);

    const auto deltaSamples = [this](int index) -> quint64 {
        return index > 0
            ? entries[index].sampleStart - entries[index - 1].sampleStart : 0;
    };
    const auto durationSamples = [this](int index) -> quint64 {
        const auto &entry = entries[index];
        return entry.sampleEnd > entry.sampleStart
            ? entry.sampleEnd - entry.sampleStart : 0;
    };
    const auto compareText = [](const QString &left, const QString &right) {
        return QString::localeAwareCompare(left, right);
    };
    const auto compareRows = [&](int leftIndex, int rightIndex) {
        const auto &left = entries[leftIndex];
        const auto &right = entries[rightIndex];
        int comparison = 0;
        switch (tableSortColumn) {
        case TimeColumn:
            comparison = left.sampleStart < right.sampleStart ? -1
                : left.sampleStart > right.sampleStart ? 1 : 0;
            break;
        case UtcTimeColumn:
            comparison = compareText(left.utcTime, right.utcTime);
            break;
        case DeltaTimeColumn:
        case DeltaSamplesColumn:
            // The first chronological annotation has no delta. Keep blank
            // values before populated values in ascending order.
            if ((leftIndex == 0) != (rightIndex == 0))
                comparison = leftIndex == 0 ? -1 : 1;
            else {
                const quint64 leftDelta = deltaSamples(leftIndex);
                const quint64 rightDelta = deltaSamples(rightIndex);
                comparison = leftDelta < rightDelta ? -1
                    : leftDelta > rightDelta ? 1 : 0;
            }
            break;
        case ChannelColumn:
            comparison = compareText(left.channelLabel, right.channelLabel);
            break;
        case EventColumn:
            comparison = compareText(
                left.event.isEmpty() ? tr("annotation") : left.event,
                right.event.isEmpty() ? tr("annotation") : right.event);
            break;
        case LabelColumn:
            comparison = compareText(left.label, right.label);
            break;
        case DurationColumn:
        case DurationSamplesColumn:
            if (isPointEvent(left.event) != isPointEvent(right.event))
                comparison = isPointEvent(left.event) ? -1 : 1;
            else {
                const quint64 leftDuration = durationSamples(leftIndex);
                const quint64 rightDuration = durationSamples(rightIndex);
                comparison = leftDuration < rightDuration ? -1
                    : leftDuration > rightDuration ? 1 : 0;
            }
            break;
        case FrequencyColumn:
            comparison = left.frequencyHz < right.frequencyHz ? -1
                : left.frequencyHz > right.frequencyHz ? 1 : 0;
            break;
        case CommentColumn:
            comparison = compareText(left.comment, right.comment);
            break;
        default:
            break;
        }
        if (comparison != 0)
            return tableSortOrder == Qt::AscendingOrder
                ? comparison < 0 : comparison > 0;
        // Time is always the ascending secondary key, even when the primary
        // column is descending, so equal values remain easy to scan.
        if (tableSortColumn != TimeColumn
            && left.sampleStart != right.sampleStart) {
            return left.sampleStart < right.sampleStart;
        }
        return leftIndex < rightIndex;
    };
    std::stable_sort(rowOrder.begin(), rowOrder.end(), compareRows);

    for (int index : rowOrder) {
        const auto &entry = entries[index];
        const quint64 duration = entry.sampleEnd > entry.sampleStart
            ? entry.sampleEnd - entry.sampleStart : 0;
        const QString durationText = isPointEvent(entry.event)
            ? QString() : formattedTime(duration, sampleRate);
        const QString deltaTimeText = index == 0 ? QString() : formattedTime(
            entry.sampleStart - entries[index - 1].sampleStart, sampleRate);
        const QString deltaSamplesText = index == 0 ? QString() : QString::number(
            entry.sampleStart - entries[index - 1].sampleStart);
        const QString durationSamplesText = isPointEvent(entry.event)
            ? QString() : QString::number(duration);
        auto item = new QTreeWidgetItem({
            formattedTime(entry.sampleStart, sampleRate),
            entry.utcTime,
            deltaTimeText,
            deltaSamplesText,
            entry.channelLabel,
            entry.event.isEmpty() ? tr("annotation") : entry.event,
            entry.label,
            durationText,
            durationSamplesText,
            formattedFrequency(entry.frequencyHz),
            entry.comment,
        });
        item->setData(TimeColumn, EntryIndexRole, static_cast<int>(index));
        item->setForeground(ChannelColumn,
                            QColor(collectionChannelColorName(entry.channel)));
        item->setForeground(EventColumn, annotationEventColor(entry.event));
        item->setToolTip(TimeColumn, tr("Sample %1").arg(entry.sampleStart));
        item->setToolTip(UtcTimeColumn, entry.utcTime);
        if (index > 0) {
            item->setToolTip(DeltaTimeColumn, tr("%1 samples since previous annotation")
                .arg(entry.sampleStart - entries[index - 1].sampleStart));
            item->setToolTip(DeltaSamplesColumn,
                tr("Samples since previous annotation"));
        }
        if (!isPointEvent(entry.event))
            item->setToolTip(DurationSamplesColumn, tr("Annotation duration in samples"));
        item->setToolTip(CommentColumn, entry.comment);
        table->addTopLevelItem(item);
    }
    if (entries.empty()) {
        auto item = new QTreeWidgetItem({
            allEntries.empty() ? tr("No annotations")
                               : tr("No annotations match the active filters")});
        item->setDisabled(true);
        table->addTopLevelItem(item);
    }
}

void AnnotationTimeline::sortTableByColumn(int column)
{
    if (column < 0 || column >= AnnotationColumnCount)
        return;
    if (column == tableSortColumn) {
        tableSortOrder = tableSortOrder == Qt::AscendingOrder
            ? Qt::DescendingOrder : Qt::AscendingOrder;
    } else {
        tableSortColumn = column;
        tableSortOrder = Qt::AscendingOrder;
    }
    int selectedEntryIndex = -1;
    if (table->currentItem()) {
        const QVariant selected = table->currentItem()->data(
            TimeColumn, EntryIndexRole);
        if (selected.isValid())
            selectedEntryIndex = selected.toInt();
    }
    table->header()->setSortIndicator(tableSortColumn, tableSortOrder);
    rebuildTable();
    if (auto selectedItem = tableItemForEntry(selectedEntryIndex))
        table->setCurrentItem(selectedItem);
}

QTreeWidgetItem *AnnotationTimeline::tableItemForEntry(int index) const
{
    if (index < 0)
        return nullptr;
    for (int row = 0; row < table->topLevelItemCount(); ++row) {
        auto item = table->topLevelItem(row);
        const QVariant entryIndex = item->data(TimeColumn, EntryIndexRole);
        if (entryIndex.isValid() && entryIndex.toInt() == index)
            return item;
    }
    return nullptr;
}

void AnnotationTimeline::rebuildFilteredAnnotations(bool resetOverview)
{
    entries.clear();
    entries.reserve(allEntries.size());
    for (const auto &entry : allEntries) {
        if (!packetFilters->matches(entry)
            || (!shownEvents.empty() && !shownEvents.contains(entry.event))
            || (!shownLabels.empty() && !shownLabels.contains(entry.label))
            || (!shownChannels.empty() && !shownChannels.contains(entry.channelLabel))
            || (!shownFrequencies.empty()
                && std::find(shownFrequencies.begin(), shownFrequencies.end(),
                             entry.frequencyHz) == shownFrequencies.end())
            || hiddenEvents.contains(entry.event)
            || hiddenLabels.contains(entry.label)
            || hiddenChannels.contains(entry.channelLabel)
            || std::find(hiddenFrequencies.begin(), hiddenFrequencies.end(),
                         entry.frequencyHz) != hiddenFrequencies.end()) {
            continue;
        }
        entries.push_back(entry);
    }

    const int filterCount = activeFilterCount();
    clearFiltersButton->setEnabled(filterCount > 0);
    updateFilterToggle();
    nextAnnotationButton->setEnabled(!entries.empty());
    rebuildTable();
    if (resetOverview) {
        // Fit the frequently inspected timing columns to the newly loaded
        // recording. Do this only on session changes so filtering does not
        // undo widths the user adjusted manually.
        for (int column : {TimeColumn, UtcTimeColumn,
                           DeltaTimeColumn, DeltaSamplesColumn}) {
            table->resizeColumnToContents(column);
            table->header()->resizeSection(
                column, table->header()->sectionSize(column) + 12);
        }
        overview->setData(entries, sampleRate, totalSamples);
    } else {
        overview->setEntries(entries);
    }
    setWindowTitle(filterCount > 0
        ? tr("Annotations (%1 of %2)").arg(entries.size()).arg(allEntries.size())
        : tr("Annotations (%1)").arg(entries.size()));
    emit annotationFilterChanged();
    if (!resetOverview)
        emit annotationSelectionCleared();
}

int AnnotationTimeline::activeFilterCount() const
{
    return packetFilters->count() + hiddenEvents.size() + hiddenLabels.size()
        + hiddenChannels.size() + shownEvents.size() + shownLabels.size()
        + shownChannels.size() + hiddenFrequencies.size()
        + shownFrequencies.size();
}

bool AnnotationTimeline::hasActiveFilters() const
{
    return activeFilterCount() > 0;
}

std::vector<QSet<int>> AnnotationTimeline::visibleAnnotationIndices() const
{
    int channelCount = 0;
    for (const auto &entry : allEntries)
        channelCount = std::max(channelCount, entry.channel + 1);

    std::vector<QSet<int>> indices(static_cast<std::size_t>(channelCount));
    for (const auto &entry : entries) {
        if (entry.channel >= 0 && entry.annotationIndex >= 0)
            indices[static_cast<std::size_t>(entry.channel)]
                .insert(entry.annotationIndex);
    }
    return indices;
}

void AnnotationTimeline::setMagnitudes(
    quint64 generation, std::vector<AnnotationTimelineMagnitude> magnitudes)
{
    if (generation != magnitudeGeneration)
        return;
    overview->setMagnitudes(std::move(magnitudes));
}

void AnnotationTimeline::setVisibleRange(quint64 sampleStart, quint64 sampleEnd)
{
    visibleSampleStart = std::min(sampleStart, sampleEnd);
    visibleSampleEnd = std::max(sampleStart, sampleEnd);
    overview->setVisibleRange(sampleStart, sampleEnd);
}

void AnnotationTimeline::setAnnotationsVisible(int state)
{
    overview->setAnnotationsVisible(state == Qt::Checked);
}

void AnnotationTimeline::addAnnotationFilter(QStringList &filter,
                                             const QString &value)
{
    if (filter.contains(value))
        return;
    filter.push_back(value);
    rebuildFilteredAnnotations(false);
}

void AnnotationTimeline::addAnnotationChannelFilter(const QString &channel)
{
    addAnnotationFilter(hiddenChannels, channel);
}

void AnnotationTimeline::addAnnotationEventFilter(const QString &event)
{
    addAnnotationFilter(hiddenEvents, event);
}

void AnnotationTimeline::addAnnotationLabelFilter(const QString &label)
{
    addAnnotationFilter(hiddenLabels, label);
}

void AnnotationTimeline::addAnnotationFrequencyFilter(double frequencyHz)
{
    if (std::find(hiddenFrequencies.begin(), hiddenFrequencies.end(), frequencyHz)
        != hiddenFrequencies.end()) {
        return;
    }
    hiddenFrequencies.push_back(frequencyHz);
    rebuildFilteredAnnotations(false);
}

void AnnotationTimeline::showOnlyAnnotationValue(
    QStringList &shown, QStringList &hidden, const QString &value)
{
    if (shown.size() == 1 && shown.front() == value && hidden.empty())
        return;
    shown = QStringList{value};
    // Exclusions on this same field are either redundant or contradictory once
    // an exact inclusion is selected. Keep filters on the other fields intact.
    hidden.clear();
    rebuildFilteredAnnotations(false);
}

void AnnotationTimeline::showOnlyAnnotationChannel(const QString &channel)
{
    showOnlyAnnotationValue(shownChannels, hiddenChannels, channel);
}

void AnnotationTimeline::showOnlyAnnotationEvent(const QString &event)
{
    showOnlyAnnotationValue(shownEvents, hiddenEvents, event);
}

void AnnotationTimeline::showOnlyAnnotationLabel(const QString &label)
{
    showOnlyAnnotationValue(shownLabels, hiddenLabels, label);
}

void AnnotationTimeline::showOnlyAnnotationFrequency(double frequencyHz)
{
    if (shownFrequencies.size() == 1
        && shownFrequencies.front() == frequencyHz
        && hiddenFrequencies.empty()) {
        return;
    }
    shownFrequencies = {frequencyHz};
    hiddenFrequencies.clear();
    rebuildFilteredAnnotations(false);
}

void AnnotationTimeline::clearAnnotationFilters()
{
    if (!hasActiveFilters())
        return;
    packetFilters->reset();
    hiddenEvents.clear();
    hiddenLabels.clear();
    hiddenChannels.clear();
    shownEvents.clear();
    shownLabels.clear();
    shownChannels.clear();
    hiddenFrequencies.clear();
    shownFrequencies.clear();
    rebuildFilteredAnnotations(false);
}

void AnnotationTimeline::hideAnnotationColumn(int column)
{
    if (column < 0 || column >= AnnotationColumnCount
        || table->isColumnHidden(column)) {
        return;
    }
    table->setColumnHidden(column, true);
    if (column != tableSortColumn)
        return;

    for (int candidate = 0; candidate < AnnotationColumnCount; ++candidate) {
        if (!table->isColumnHidden(candidate)) {
            tableSortColumn = candidate;
            tableSortOrder = Qt::AscendingOrder;
            table->header()->setSortIndicator(tableSortColumn, tableSortOrder);
            rebuildTable();
            return;
        }
    }
    table->header()->setSortIndicatorShown(false);
}

void AnnotationTimeline::restoreAnnotationColumns()
{
    for (int column = 0; column < AnnotationColumnCount; ++column)
        table->setColumnHidden(column, false);
    table->header()->setSortIndicatorShown(true);
    table->header()->setSortIndicator(tableSortColumn, tableSortOrder);
}

void AnnotationTimeline::showAnnotationColumnMenu(
    int column, const QPoint &globalPosition)
{
    QMenu menu;
    QAction *deleteAction = nullptr;
    if (column >= 0 && column < AnnotationColumnCount
        && !table->isColumnHidden(column)) {
        deleteAction = menu.addAction(
            tr("Delete column \"%1\"").arg(table->headerItem()->text(column)));
    }

    bool hasHiddenColumns = false;
    for (int candidate = 0; candidate < AnnotationColumnCount; ++candidate)
        hasHiddenColumns = hasHiddenColumns || table->isColumnHidden(candidate);
    QAction *restoreAction = nullptr;
    if (hasHiddenColumns) {
        if (deleteAction)
            menu.addSeparator();
        restoreAction = menu.addAction(tr("Restore deleted columns"));
    }
    if (menu.isEmpty())
        return;

    QAction *selected = menu.exec(globalPosition);
    if (selected == deleteAction)
        hideAnnotationColumn(column);
    else if (selected == restoreAction)
        restoreAnnotationColumns();
}

void AnnotationTimeline::showAnnotationFilterMenu(
    int index, const QPoint &globalPosition)
{
    if (index < 0 || index >= static_cast<int>(entries.size()))
        return;
    const auto &entry = entries[index];
    const auto escaped = [](QString value) { return value.replace('&', "&&"); };

    QMenu menu;
    auto showMenu = menu.addMenu(tr("Show only matches"));
    const QString eventName = entry.event.isEmpty() ? tr("annotation") : entry.event;
    auto showEventAction = showMenu->addAction(
        tr("Event: %1").arg(escaped(eventName)));
    showEventAction->setEnabled(
        shownEvents.size() != 1 || shownEvents.front() != entry.event);

    QAction *showLabelAction = nullptr;
    if (!entry.label.isEmpty()) {
        showLabelAction = showMenu->addAction(
            tr("Label: %1").arg(escaped(entry.label)));
        showLabelAction->setEnabled(
            shownLabels.size() != 1 || shownLabels.front() != entry.label);
    }

    QAction *showChannelAction = nullptr;
    if (!entry.channelLabel.isEmpty()) {
        showChannelAction = showMenu->addAction(
            tr("Channel: %1").arg(escaped(entry.channelLabel)));
        showChannelAction->setEnabled(
            shownChannels.size() != 1 || shownChannels.front() != entry.channelLabel);
    }

    auto showFrequencyAction = showMenu->addAction(
        tr("Frequency: %1").arg(formattedFrequency(entry.frequencyHz)));
    showFrequencyAction->setEnabled(
        shownFrequencies.size() != 1
        || shownFrequencies.front() != entry.frequencyHz);

    auto hideMenu = menu.addMenu(tr("Add filter (hide matches)"));
    auto eventAction = hideMenu->addAction(
        tr("Event: %1").arg(escaped(eventName)));
    eventAction->setEnabled(!hiddenEvents.contains(entry.event));

    QAction *labelAction = nullptr;
    if (!entry.label.isEmpty()) {
        labelAction = hideMenu->addAction(
            tr("Label: %1").arg(escaped(entry.label)));
        labelAction->setEnabled(!hiddenLabels.contains(entry.label));
    }

    QAction *channelAction = nullptr;
    if (!entry.channelLabel.isEmpty()) {
        channelAction = hideMenu->addAction(
            tr("Channel: %1").arg(escaped(entry.channelLabel)));
        channelAction->setEnabled(!hiddenChannels.contains(entry.channelLabel));
    }

    auto frequencyAction = hideMenu->addAction(
        tr("Frequency: %1").arg(formattedFrequency(entry.frequencyHz)));
    frequencyAction->setEnabled(
        std::find(hiddenFrequencies.begin(), hiddenFrequencies.end(),
                  entry.frequencyHz) == hiddenFrequencies.end());

    QAction *clearAction = nullptr;
    if (clearFiltersButton->isEnabled()) {
        menu.addSeparator();
        clearAction = menu.addAction(tr("Clear all annotation filters"));
    }

    QAction *selected = menu.exec(globalPosition);
    if (selected == showEventAction)
        showOnlyAnnotationEvent(entry.event);
    else if (selected == showLabelAction)
        showOnlyAnnotationLabel(entry.label);
    else if (selected == showChannelAction)
        showOnlyAnnotationChannel(entry.channelLabel);
    else if (selected == showFrequencyAction)
        showOnlyAnnotationFrequency(entry.frequencyHz);
    else if (selected == eventAction)
        addAnnotationEventFilter(entry.event);
    else if (selected == labelAction)
        addAnnotationLabelFilter(entry.label);
    else if (selected == channelAction)
        addAnnotationChannelFilter(entry.channelLabel);
    else if (selected == frequencyAction)
        addAnnotationFrequencyFilter(entry.frequencyHz);
    else if (selected == clearAction)
        clearAnnotationFilters();
}

void AnnotationTimeline::activateNextAnnotation()
{
    if (entries.empty())
        return;

    if (table->currentItem()) {
        const QVariant selected = table->currentItem()->data(
            TimeColumn, EntryIndexRole);
        if (selected.isValid()) {
            const int selectedIndex = selected.toInt();
            if (selectedIndex >= 0
                && selectedIndex < static_cast<int>(entries.size())) {
                const quint64 selectedSample = entries[selectedIndex].sampleStart;
                if (selectedSample >= visibleSampleStart
                    && selectedSample <= visibleSampleEnd) {
                    activateEntry((selectedIndex + 1)
                                  % static_cast<int>(entries.size()));
                    return;
                }
            }
        }
    }

    const quint64 reference = visibleSampleStart
        + (visibleSampleEnd - visibleSampleStart) / 2;
    auto next = std::upper_bound(
        entries.begin(), entries.end(), reference,
        [](quint64 sample, const AnnotationTimelineEntry &entry) {
            return sample < entry.sampleStart;
        });
    if (next == entries.end())
        next = entries.begin();
    activateEntry(static_cast<int>(std::distance(entries.begin(), next)));
}

void AnnotationTimeline::selectAnnotation(quint64 sample, int channel,
                                          double frequencyOffsetHz,
                                          int annotationIndex)
{
    const auto matches = [=](const AnnotationTimelineEntry &entry) {
        return entry.channel == channel
            && entry.annotationIndex == annotationIndex;
    };
    auto selected = std::find_if(entries.begin(), entries.end(), matches);
    if (selected == entries.end()) {
        // An external selection can target an annotation hidden by the current
        // filter. Reveal it so the selection always has a table target.
        auto unfiltered = std::find_if(allEntries.begin(), allEntries.end(), matches);
        if (unfiltered != allEntries.end()) {
            hiddenEvents.clear();
            hiddenLabels.clear();
            hiddenChannels.clear();
            shownEvents.clear();
            shownLabels.clear();
            shownChannels.clear();
            hiddenFrequencies.clear();
            shownFrequencies.clear();
            rebuildFilteredAnnotations(false);
            selected = std::find_if(entries.begin(), entries.end(), matches);
        }
    }

    // Older callers/data may not have a source annotation index. Fall back to
    // the closest frequency annotation at the requested sample and channel.
    if (selected == entries.end()) {
        double closestDistance = std::numeric_limits<double>::infinity();
        for (auto entry = entries.begin(); entry != entries.end(); ++entry) {
            if (entry->sampleStart != sample || entry->channel != channel)
                continue;
            const double distance = std::abs(
                entry->frequencyOffsetHz - frequencyOffsetHz);
            if (distance < closestDistance) {
                selected = entry;
                closestDistance = distance;
            }
        }
    }
    if (selected == entries.end())
        return;

    const int index = static_cast<int>(std::distance(entries.begin(), selected));
    activateEntry(index);
    if (auto item = tableItemForEntry(index))
        table->scrollToItem(item, QAbstractItemView::PositionAtCenter);
}

void AnnotationTimeline::activateEntry(int index)
{
    if (index < 0 || index >= static_cast<int>(entries.size()))
        return;
    table->setCurrentItem(tableItemForEntry(index));
    overview->setSelectedEntry(index);
    const auto &entry = entries[index];
    emit annotationActivated(entry.sampleStart, entry.channel,
                             entry.frequencyOffsetHz);
}

void AnnotationTimeline::tableItemClicked(QTreeWidgetItem *item, int)
{
    if (!item)
        return;
    activateEntry(item->data(TimeColumn, EntryIndexRole).toInt());
}
