/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QDockWidget>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtGlobal>
#include <Qt>

#include <vector>

class AnnotationTimelineOverview;
class PacketFilterBar;
class QEvent;
class QPoint;
class QPushButton;
class QToolButton;
class QSplitter;
class QTreeWidget;
class QTreeWidgetItem;
class QWidget;

struct AnnotationTimelineEntry
{
    quint64 sampleStart = 0;
    quint64 sampleEnd = 0;
    int channel = 0;
    QString channelLabel;
    QString event;
    QString label;
    QString comment;
    double frequencyHz = 0.0;
    double frequencyOffsetHz = 0.0;
    int annotationIndex = -1;
    QString utcTime;
    QString transmitterId;
    QString protocol;
    QString rfChannel;
    QString receiverId;
    QString advertiser;
    QString accessAddress;
};

struct AnnotationTimelineMagnitude
{
    int channel = 0;
    QString channelLabel;
    std::vector<float> powerDb;
};

class AnnotationTimeline : public QDockWidget
{
    Q_OBJECT

public:
    explicit AnnotationTimeline(const QString &title, QWidget *parent = nullptr);
    quint64 setAnnotations(std::vector<AnnotationTimelineEntry> entries,
                           double sampleRate, quint64 totalSamples);
    // Same recording, changed annotations: keeps filters, sorting and magnitudes.
    void replaceAnnotations(std::vector<AnnotationTimelineEntry> entries);
    void setMagnitudes(quint64 generation,
                       std::vector<AnnotationTimelineMagnitude> magnitudes);
    void setVisibleRange(quint64 sampleStart, quint64 sampleEnd);
    bool hasActiveFilters() const;
    int hiddenFilterHeight() const;
    std::vector<QSet<int>> visibleAnnotationIndices() const;

public slots:
    void setSampleRate(double sampleRate);
    void addAnnotationChannelFilter(const QString &channel);
    void addAnnotationEventFilter(const QString &event);
    void addAnnotationLabelFilter(const QString &label);
    void addAnnotationFrequencyFilter(double frequencyHz);
    void showOnlyAnnotationChannel(const QString &channel);
    void showOnlyAnnotationEvent(const QString &event);
    void showOnlyAnnotationLabel(const QString &label);
    void showOnlyAnnotationFrequency(double frequencyHz);
    void activateNextAnnotation();
    void clearAnnotationFilters();
    void hideAnnotationColumn(int column);
    void restoreAnnotationColumns();
    void setAnnotationsVisible(int state);
    void selectAnnotation(quint64 sample, int channel,
                          double frequencyOffsetHz, int annotationIndex);

signals:
    void annotationActivated(quint64 sample, int channel,
                             double frequencyOffsetHz);
    void annotationSelectionCleared();
    void annotationFilterChanged();
    void timeActivated(quint64 sample);
    void timeRangeActivated(quint64 sampleStart, quint64 sampleEnd, int anchor);
    void timeRangeMoved(quint64 sampleStart, quint64 sampleEnd);

protected:
    bool event(QEvent *event) override;

private:
    AnnotationTimelineOverview *overview;
    PacketFilterBar *packetFilters;
    QToolButton *filterToggle;
    void updateFilterToggle();
    QPushButton *nextAnnotationButton;
    QPushButton *clearFiltersButton;
    QWidget *dockResizeHandle;
    QSplitter *splitter;
    QTreeWidget *table;
    std::vector<AnnotationTimelineEntry> allEntries;
    std::vector<AnnotationTimelineEntry> entries;
    QStringList hiddenEvents;
    QStringList hiddenLabels;
    QStringList hiddenChannels;
    QStringList shownEvents;
    QStringList shownLabels;
    QStringList shownChannels;
    std::vector<double> hiddenFrequencies;
    std::vector<double> shownFrequencies;
    double sampleRate = 0.0;
    quint64 totalSamples = 0;
    quint64 magnitudeGeneration = 0;
    quint64 visibleSampleStart = 0;
    quint64 visibleSampleEnd = 0;
    int tableSortColumn = 0;
    Qt::SortOrder tableSortOrder = Qt::AscendingOrder;

    void addAnnotationFilter(QStringList &filter, const QString &value);
    void showOnlyAnnotationValue(QStringList &shown, QStringList &hidden,
                                 const QString &value);
    int activeFilterCount() const;
    void activateEntry(int index);
    void rebuildFilteredAnnotations(bool resetOverview);
    void rebuildTable();
    void sortTableByColumn(int column);
    QTreeWidgetItem *tableItemForEntry(int index) const;
    void showAnnotationFilterMenu(int index, const QPoint &globalPosition);
    void showAnnotationColumnMenu(int column, const QPoint &globalPosition);
    void tableItemClicked(QTreeWidgetItem *item, int column);
};
