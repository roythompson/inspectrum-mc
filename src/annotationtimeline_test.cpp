/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "annotationtimeline.h"

#include <QApplication>
#include <QColor>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QEventLoop>
#include <QTimer>
#include <QHeaderView>
#include <QImage>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPixmap>
#include <QPushButton>
#include <QSplitter>
#include <QTreeWidget>
#include <QToolButton>
#include <QWidget>

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

static void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

static void testCollapsedFiltersReturnSpaceToPlot()
{
    QMainWindow window;
    window.setAnimated(false);
    auto plot = new QWidget;
    window.setCentralWidget(plot);
    auto timeline = new AnnotationTimeline("Annotations", &window);
    window.addDockWidget(Qt::BottomDockWidgetArea, timeline);
    auto toggle = timeline->findChild<QToolButton *>("toggleAnnotationFilters");
    const bool initial = toggle->isChecked();
    toggle->setChecked(true);
    AnnotationTimelineEntry packet;
    packet.protocol = "Telemetry";
    packet.rfChannel = "Telemetry ch 1";
    packet.transmitterId = "sender";
    packet.receiverId = "receiver";
    packet.accessAddress = "link";
    packet.advertiser = "advertiser";
    timeline->setAnnotations({packet}, 1e6, 1000);
    auto settle = []() {
        for (int i = 0; i < 5; ++i)
            QApplication::processEvents();
    };
    window.show();
    for (int width : {1300, 540}) {
        window.resize(width, 760);
        settle();
        window.resizeDocks({timeline}, {280}, Qt::Vertical);
        settle();
        const int expanded = plot->height();
        toggle->click();
        settle();
        const int gained = plot->height() - expanded;
        require(gained > 0 && std::abs(gained - timeline->hiddenFilterHeight()) <= 1
                    && toggle->isVisible(), "collapsed row did not return space to plot");
        toggle->click();
        settle();
        require(std::abs(plot->height() - expanded) <= 1, "expanding changed the original dock height");
    }
    toggle->setChecked(initial);
}

static void testPacketFilters()
{
    AnnotationTimeline timeline("Annotations");
    AnnotationTimelineEntry wifi{100, 110, 0, "Low", "", "Packet", "", 0, 0, 0};
    wifi.protocol = "Wi-Fi";
    wifi.rfChannel = "Wi-Fi ch 6";
    wifi.transmitterId = "aa:bb:cc";
    wifi.receiverId = "ff:ff:ff";
    auto paired = wifi;
    paired.channel = 1;
    paired.channelLabel = "Low 2";
    auto adv = wifi;
    adv.annotationIndex = 1;
    adv.protocol = "BLE advertising";
    adv.rfChannel = "BLE ch 38";
    adv.advertiser = adv.receiverId = "aa:11:22";
    auto data = AnnotationTimelineEntry{200, 210, 0, "Low", "", "Link", "", 0, 0, 2};
    data.protocol = "BLE data";
    data.rfChannel = "BLE ch 6";
    data.accessAddress = "0xABCD1234";
    timeline.setAnnotations({wifi, paired, adv, data}, 1e6, 1000);
    auto toggle = timeline.findChild<QToolButton *>("toggleAnnotationFilters");
    require(toggle && !toggle->isHidden(), "no filter toggle");
    const bool expanded = toggle->isChecked();
    toggle->setChecked(true);
    auto choose = [&](const char *name, const QString &value) {
        auto box = timeline.findChild<QComboBox *>(name);
        require(box && box->findData(value) > 0, "missing filter value");
        box->setCurrentIndex(box->findData(value));
        box->activated(box->currentIndex());
    };
    auto visible = [&] { return timeline.visibleAnnotationIndices(); };
    for (auto check : timeline.findChildren<QCheckBox *>())
        if (check->text() == "Wi-Fi")
            check->click();
    require(visible()[0] == QSet<int>({1, 2}) && visible()[1].isEmpty(), "Wi-Fi still visible");
    choose("packetAdvertiser", "aa:11:22");
    choose("packetRx", "aa:11:22");
    require(visible()[0] == QSet<int>({1}), "advertiser filter lost the scan request");
    timeline.clearAnnotationFilters();
    choose("packetAA", "0xABCD1234");
    require(visible()[0] == QSet<int>({2}), "link filter included another packet");
    toggle->click();
    require(!timeline.findChild<QComboBox *>("packetAA")->isVisibleTo(&timeline)
            && timeline.hasActiveFilters() && visible()[0] == QSet<int>({2}),
            "hiding the filters cleared the link selection");
    AnnotationTimeline reopened("Annotations");
    require(!reopened.findChild<QToolButton *>("toggleAnnotationFilters")->isChecked(),
            "collapsed preference did not persist");
    toggle->click();
    require(timeline.findChild<QComboBox *>("packetAA")->currentData() == "0xABCD1234",
            "expanding lost the selected link");
    choose("packetChannel", "Wi-Fi ch 6");
    require(visible()[0].isEmpty(), "matched BLE channel by Wi-Fi channel number");
    toggle->click();
    timeline.findChild<QPushButton *>("clearAnnotationFiltersButton")->click();
    require(!timeline.hasActiveFilters() && !toggle->isChecked(),
            "clearing hidden filters failed");
    toggle->click();
    auto tx = timeline.findChild<QComboBox *>("packetTx");
    require(tx && tx->itemText(1).endsWith("(1)"), "paired stream inflated count");
    tx->lineEdit()->insert("BB:CC");
    QEventLoop loop;
    QTimer::singleShot(300, &loop, &QEventLoop::quit);
    loop.exec();
    require(visible()[0] == QSet<int>({0, 1}) && visible()[1].contains(0), "substring filter failed");
    timeline.showOnlyAnnotationChannel("Low");
    timeline.replaceAnnotations({wifi, paired, adv, data});
    require(visible()[1].isEmpty() && visible()[0].size() == 2, "edit lost filters");
    timeline.clearAnnotationFilters();
    require(!timeline.hasActiveFilters() && visible()[0].size() == 3, "clear failed");
    choose("packetTx", "aa:bb:cc");
    timeline.setAnnotations({data}, 1e6, 1000);
    require(!timeline.hasActiveFilters() && visible()[0].contains(2), "stale filters after reload");
    AnnotationTimelineEntry custom;
    custom.protocol = "Novel telemetry";
    custom.annotationIndex = 0;
    timeline.setAnnotations({custom}, 1e6, 1000);
    auto choices = timeline.findChildren<QCheckBox *>();
    require(choices.size() == 1 && choices.front()->text() == "Novel telemetry"
            && !choices.front()->isHidden(), "protocol-only recording failed discovery");
    choices.front()->click();
    require(visible()[0].isEmpty(), "unknown protocol checkbox did not filter");
    timeline.replaceAnnotations({custom, AnnotationTimelineEntry{}});
    require(timeline.findChildren<QCheckBox *>().size() == 2 && timeline.hasActiveFilters(),
            "manual edits did not preserve discovered filters");
    toggle->setChecked(expanded);
}

static void testSampleRateChange()
{
    AnnotationTimeline timeline("Annotations");
    timeline.setAnnotations({
        {1000, 1100, 0, "Channel C", "gap", "interval", "",
         0, 0, 0, "2000-01-01T00:00:03Z"},
        {2000, 2000, 0, "Channel C", "context", "point", "", 0, 0, 1},
        {3000, 3100, 1, "Other", "gap", "hidden", "", 0, 0, 0},
    }, 1000.0, 4000);
    timeline.showOnlyAnnotationChannel("Channel C");
    auto table = timeline.findChild<QTreeWidget *>();
    // Reverse time order so updates must use entry indices, not row indices.
    table->header()->sectionClicked(0);
    auto interval = table->topLevelItem(1);
    auto point = table->topLevelItem(0);
    table->setCurrentItem(interval);
    require(interval->text(0) == "1 s" && interval->text(7) == "100ms",
            "sample-rate fixture did not start at the metadata rate");

    timeline.setSampleRate(2000.0);
    require(interval->text(0) == "500ms" && interval->text(7) == "50ms",
            "sample-rate change did not refresh annotation time and duration");
    require(point->text(0) == "1 s" && point->text(2) == "500ms"
                && point->text(7).isEmpty(),
            "sample-rate change did not refresh delta time or preserve point events");
    require(interval->text(1) == "2000-01-01T00:00:03Z"
                && interval->text(8) == "100" && point->text(3) == "1000",
            "sample-rate change altered recorded UTC or sample counts");
    require(table->currentItem() == interval && table->topLevelItem(0) == point
                && timeline.hasActiveFilters() && table->topLevelItemCount() == 2,
            "sample-rate change reset selection, sorting, or filters");
    timeline.clearAnnotationFilters();
    require(table->topLevelItem(0)->text(0) == "1.5 s",
            "previously filtered annotations did not use the updated rate");
}

static void testReplacedAnnotationsKeepFilters()
{
    AnnotationTimeline timeline("Annotations");
    timeline.setAnnotations({
        {1000, 1100, 0, "Channel C", "gap", "interval", "", 0, 0, 0},
        {3000, 3100, 1, "Other", "gap", "hidden", "", 0, 0, 0},
    }, 1000.0, 4000);
    timeline.showOnlyAnnotationChannel("Channel C");

    timeline.replaceAnnotations({
        {1000, 1100, 0, "Channel C", "gap", "interval", "", 0, 0, 0},
        {2000, 2100, 0, "Channel C", "manual", "Burst", "", 0, 0, 1},
        {3000, 3100, 1, "Other", "gap", "hidden", "", 0, 0, 0},
    });

    auto table = timeline.findChild<QTreeWidget *>();
    require(timeline.hasActiveFilters() && table->topLevelItemCount() == 2
                && table->topLevelItem(1)->text(6) == "Burst",
            "replacing the annotations dropped the filters or the new annotation");
}

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    try {
        testCollapsedFiltersReturnSpaceToPlot();
        testPacketFilters();
        testSampleRateChange();
        testReplacedAnnotationsKeepFilters();
        AnnotationTimeline timeline("Annotations");
        require(timeline.features().testFlag(QDockWidget::DockWidgetClosable)
                    && timeline.features().testFlag(QDockWidget::DockWidgetMovable)
                    && timeline.features().testFlag(QDockWidget::DockWidgetFloatable),
                "annotation panel was not movable and floatable");
        auto table = timeline.findChild<QTreeWidget *>();
        require(table != nullptr, "annotation table was not created");
        require(table->isHidden(),
                "empty annotation table was visible before loading a file");
        const quint64 magnitudeGeneration = timeline.setAnnotations({
            {200, 220, 1, "Channel A", "gap", "second", "later",
             101e6, 1e6, -1, "2000-01-01T00:00:04Z"},
            {100, 110, 0, "Channel C", "calibration", "first", "earlier",
             99e6, -1e6, -1, "2000-01-01T00:00:03Z"},
            {300, 900, 0, "Channel C", "context", "frequency change", "active state",
             100e6, 0.0, -1, "2000-01-01T00:00:05Z"},
        }, 1000.0, 1000);
        std::vector<float> magnitude(100, -60.0f);
        for (int index = 45; index < 60; ++index)
            magnitude[index] = -20.0f;
        for (int index = 80; index < 100; ++index)
            magnitude[index] = std::numeric_limits<float>::quiet_NaN();
        timeline.setMagnitudes(magnitudeGeneration, {
            {0, "Channel C", magnitude},
            {1, "Channel A", std::vector<float>(100, -50.0f)},
        });
        timeline.setVisibleRange(400, 650);

        require(!table->isHidden(),
                "annotation table did not appear for an annotated file");
        require(table->contextMenuPolicy() == Qt::CustomContextMenu,
                "annotation table did not accept row context menus");
        require(table->header()->contextMenuPolicy() == Qt::CustomContextMenu,
                "annotation table header did not accept column context menus");
        require(table->topLevelItemCount() == 3,
                "annotation timeline did not contain every entry");
        for (int column : {0, 1, 2, 3}) {
            for (int row = 0; row < table->topLevelItemCount(); ++row) {
                const QString value = table->topLevelItem(row)->text(column);
                require(value.isEmpty()
                        || table->fontMetrics().horizontalAdvance(value) + 12
                            <= table->header()->sectionSize(column),
                        "timing column was too narrow for its initial values");
            }
        }
        for (int column = 0; column < table->columnCount(); ++column) {
            require(table->header()->sectionResizeMode(column)
                        == QHeaderView::Interactive,
                    "annotation table column was not user-resizable");
        }
        const int originalLabelWidth = table->header()->sectionSize(6);
        table->header()->resizeSection(6, originalLabelWidth + 40);
        require(table->header()->sectionSize(6) == originalLabelWidth + 40,
                "annotation table rejected an interactive column resize");
        timeline.hideAnnotationColumn(10);
        require(table->isColumnHidden(10),
                "annotation table column was not deleted");
        timeline.restoreAnnotationColumns();
        require(!table->isColumnHidden(10),
                "deleted annotation table columns were not restored");
        require(table->headerItem()->text(1) == "UTC Time"
                    && table->topLevelItem(0)->text(1)
                        == "2000-01-01T00:00:03Z",
                "annotation table did not include the UTC time column");
        require(table->headerItem()->text(2) == QString::fromUtf8("Δ Time"),
                "annotation table did not include the time-difference column");
        require(table->headerItem()->text(3) == QString::fromUtf8("Δ Samples"),
                "annotation table did not include the sample-difference column");
        require(table->topLevelItem(0)->text(2).isEmpty()
                && table->topLevelItem(1)->text(2) == "100ms",
                "annotation time difference was not measured from the previous row");
        require(table->topLevelItem(0)->text(3).isEmpty()
                && table->topLevelItem(1)->text(3) == "100",
                "annotation sample difference was not measured from the previous row");
        require(table->topLevelItem(0)->text(6) == "first",
                "annotation timeline was not sorted chronologically");
        require(table->topLevelItem(1)->text(7) == "20ms"
                && table->topLevelItem(1)->text(8) == "20",
                "interval annotation duration was not displayed");
        require(table->topLevelItem(2)->text(7).isEmpty()
                && table->topLevelItem(2)->text(8).isEmpty(),
                "context change was displayed as a duration event");
        require(table->header()->isSortIndicatorShown()
                    && table->header()->sortIndicatorSection() == 0
                    && table->header()->sortIndicatorOrder() == Qt::AscendingOrder,
                "annotation table did not initially advertise chronological sorting");
        table->header()->sectionClicked(4);
        require(table->topLevelItem(0)->text(4) == "Channel A"
                    && table->topLevelItem(1)->text(4) == "Channel C"
                    && table->topLevelItem(1)->text(0) == "100ms"
                    && table->topLevelItem(2)->text(0) == "300ms",
                "channel sorting did not use ascending time as its secondary key");
        table->header()->sectionClicked(4);
        require(table->topLevelItem(0)->text(4) == "Channel C"
                    && table->topLevelItem(0)->text(0) == "100ms"
                    && table->topLevelItem(1)->text(0) == "300ms"
                    && table->topLevelItem(2)->text(4) == "Channel A",
                "descending channel sorting did not retain ascending time ties");
        table->header()->sectionClicked(9);
        require(table->topLevelItem(0)->text(9) == "99MHz"
                    && table->topLevelItem(2)->text(9) == "101MHz",
                "frequency column was sorted as text instead of numerically");
        table->header()->sectionClicked(0);
        require(table->topLevelItem(0)->text(0) == "100ms"
                    && table->topLevelItem(2)->text(0) == "300ms",
                "time column did not restore chronological sorting");
        auto clearFilters = timeline.findChild<QPushButton *>(
            "clearAnnotationFiltersButton");
        require(clearFilters != nullptr && !clearFilters->isEnabled(),
                "annotation filter reset control had an invalid initial state");
        int filterChangeCount = 0;
        QObject::connect(&timeline, &AnnotationTimeline::annotationFilterChanged,
                         [&]() { ++filterChangeCount; });
        timeline.addAnnotationEventFilter("context");
        require(table->topLevelItemCount() == 2 && clearFilters->isEnabled()
                    && timeline.hasActiveFilters() && filterChangeCount == 1,
                "annotation event filter did not update the table");
        clearFilters->click();
        require(table->topLevelItemCount() == 3 && !clearFilters->isEnabled()
                    && !timeline.hasActiveFilters() && filterChangeCount == 2,
                "clearing annotation filters did not restore the table");
        timeline.showOnlyAnnotationEvent("context");
        require(table->topLevelItemCount() == 1
                    && table->topLevelItem(0)->text(5) == "context"
                    && clearFilters->isEnabled(),
                "show-only event filter retained nonmatching annotations");
        clearFilters->click();
        timeline.showOnlyAnnotationChannel("Channel C");
        timeline.showOnlyAnnotationEvent("context");
        require(table->topLevelItemCount() == 1
                    && table->topLevelItem(0)->text(4) == "Channel C"
                    && table->topLevelItem(0)->text(5) == "context",
                "show-only filters on different columns did not combine");
        clearFilters->click();
        require(table->topLevelItemCount() == 3 && !clearFilters->isEnabled(),
                "clearing show-only filters did not restore the table");
        timeline.showOnlyAnnotationFrequency(100e6);
        require(table->topLevelItemCount() == 1
                    && table->topLevelItem(0)->text(9) == "100MHz",
                "show-only frequency filter retained other frequencies");
        clearFilters->click();
        timeline.addAnnotationFrequencyFilter(100e6);
        require(table->topLevelItemCount() == 2,
                "hidden frequency filter retained the excluded frequency");
        clearFilters->click();
        require(table->topLevelItemCount() == 3 && !clearFilters->isEnabled(),
                "clearing frequency filters did not restore the table");

        quint64 activatedSample = 0;
        int activatedChannel = -1;
        double activatedFrequency = 0.0;
        QObject::connect(&timeline, &AnnotationTimeline::annotationActivated,
            [&](quint64 sample, int channel, double frequency) {
                activatedSample = sample;
                activatedChannel = channel;
                activatedFrequency = frequency;
            });
        table->header()->sectionClicked(4);
        auto sortedFirstItem = table->topLevelItem(0);
        table->itemClicked(sortedFirstItem, 4);
        require(activatedSample == 200 && activatedChannel == 1
                    && table->currentItem() == sortedFirstItem,
                "clicking a sorted row activated or selected a different annotation");
        table->header()->sectionClicked(0);
        table->itemClicked(table->topLevelItem(0), 0);
        require(activatedSample == 100 && activatedChannel == 0
                && std::abs(activatedFrequency + 1e6) < 0.1,
                "clicking an annotation did not activate its timeline position");

        timeline.setAnnotations({
            {200, 220, 1, "Channel A", "gap", "second", "later",
             101e6, 1e6, 7},
            {100, 110, 0, "Channel C", "calibration", "first", "earlier",
             99e6, -1e6, 3},
            {300, 900, 0, "Channel C", "context", "frequency change", "active state",
             100e6, 0.0, 8},
        }, 1000.0, 1000);
        timeline.selectAnnotation(100, 0, -1e6, 3);
        require(table->currentItem() == table->topLevelItem(0)
                    && activatedSample == 100 && activatedChannel == 0,
                "spectrogram annotation selection did not select its table row");
        timeline.showOnlyAnnotationEvent("context");
        const auto visibleIndices = timeline.visibleAnnotationIndices();
        require(visibleIndices.size() == 2
                    && visibleIndices[0].size() == 1
                    && visibleIndices[0].contains(8)
                    && visibleIndices[1].isEmpty(),
                "annotation event filter did not expose the matching plot indices");
        clearFilters->click();

        auto nextAnnotation = timeline.findChild<QPushButton *>("nextAnnotationButton");
        require(nextAnnotation != nullptr && nextAnnotation->isEnabled(),
                "next annotation button was not available");
        timeline.setVisibleRange(100, 200);
        nextAnnotation->click();
        require(activatedSample == 200 && activatedChannel == 1,
                "next annotation did not advance beyond the current view center");
        nextAnnotation->click();
        require(activatedSample == 300 && activatedChannel == 0,
                "next annotation repeated the selected event when the view could not move");
        timeline.setVisibleRange(250, 350);
        nextAnnotation->click();
        require(activatedSample == 100 && activatedChannel == 0,
                "next annotation did not wrap after the final annotation");

        timeline.resize(1100, 360);
        timeline.show();
        application.processEvents();
        auto overview = timeline.findChild<QWidget *>("annotationTimelineOverview");
        require(overview != nullptr, "annotation overview was not created");
        auto splitter = timeline.findChild<QSplitter *>("annotationTimelineSplitter");
        require(splitter != nullptr && splitter->orientation() == Qt::Vertical,
                "annotation timeline did not provide a vertical resize handle");
        const int originalOverviewHeight = overview->height();
        splitter->setSizes({originalOverviewHeight + 60, 80});
        application.processEvents();
        require(overview->height() > originalOverviewHeight,
                "annotation overview could not be resized vertically");
        const auto timelineX = [overview](quint64 sample) {
            constexpr int labelWidth = 150;
            constexpr int rightMargin = 12;
            return labelWidth + static_cast<int>(
                sample * (overview->width() - labelWidth - rightMargin) / 1000);
        };
        const auto clickOverview = [overview](const QPoint &position) {
            QMouseEvent press(
                QEvent::MouseButtonPress, position,
                Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(overview, &press);
            QMouseEvent release(
                QEvent::MouseButtonRelease, position,
                Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(overview, &release);
        };
        // Duration-bearing state intervals occupy dedicated Valid Data and
        // Calibration tracks. Tunes are context point markers in channel rows.
        const QPoint annotationPosition(timelineX(100) + 2, 52);
        const QImage stateTracksImage = overview->grab().toImage();
        const QColor calibrationTrackColor = stateTracksImage.pixelColor(
            annotationPosition);
        require(calibrationTrackColor.red() > 180
                    && calibrationTrackColor.green() > 90
                    && calibrationTrackColor.blue() < 100,
                "calibration interval was not visible in its dedicated state track");
        activatedSample = 0;
        clickOverview(annotationPosition);
        require(activatedSample == 100,
                "dedicated state-track interval was not clickable");
        const QPoint contextPosition(timelineX(300), 70);
        activatedSample = 0;
        clickOverview(contextPosition);
        application.processEvents();
        require(activatedSample == 300,
                "context marker was not selected for highlighting");
        const QPixmap selectedOverview = overview->grab();
        const QImage selectedImage = selectedOverview.toImage();
        const qreal pixelRatio = selectedOverview.devicePixelRatio();
        const QColor selectedColor = selectedImage.pixelColor(
            static_cast<int>(contextPosition.x() * pixelRatio),
            static_cast<int>(contextPosition.y() * pixelRatio));
        require(selectedColor.red() > 200 && selectedColor.green() < 140
                    && selectedColor.blue() < 140,
                "selected timeline annotation was not highlighted in red");
        clickOverview(annotationPosition);
        timeline.setAnnotationsVisible(Qt::Unchecked);
        application.processEvents();
        activatedSample = 0;
        clickOverview(annotationPosition);
        require(activatedSample == 0,
                "hidden timeline annotation marker remained clickable");
        timeline.setAnnotationsVisible(Qt::Checked);
        application.processEvents();
        quint64 activatedTime = 0;
        QObject::connect(&timeline, &AnnotationTimeline::timeActivated,
                         [&](quint64 sample) { activatedTime = sample; });
        QMouseEvent click(
            QEvent::MouseButtonPress,
            QPoint(overview->width() * 3 / 4, overview->height() - 3),
            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &click);
        QMouseEvent clickRelease(
            QEvent::MouseButtonRelease,
            QPoint(overview->width() * 3 / 4, overview->height() - 3),
            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &clickRelease);
        require(activatedTime > 500 && activatedTime < 900,
                "clicking the overview did not activate the clicked time");

        quint64 rangeStart = 0;
        quint64 rangeEnd = 0;
        int rangeAnchor = -1;
        QObject::connect(&timeline, &AnnotationTimeline::timeRangeActivated,
            [&](quint64 start, quint64 end, int anchor) {
                rangeStart = start;
                rangeEnd = end;
                rangeAnchor = anchor;
            });
        quint64 movedStart = 0;
        quint64 movedEnd = 0;
        QObject::connect(&timeline, &AnnotationTimeline::timeRangeMoved,
            [&](quint64 start, quint64 end) {
                movedStart = start;
                movedEnd = end;
            });
        const QPoint dragStart(overview->width() / 3, overview->height() - 3);
        const QPoint dragEnd(overview->width() * 2 / 3, overview->height() - 3);
        QMouseEvent dragPress(
            QEvent::MouseButtonPress, dragStart,
            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &dragPress);
        QMouseEvent dragMove(
            QEvent::MouseMove, dragEnd,
            Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &dragMove);
        QMouseEvent dragRelease(
            QEvent::MouseButtonRelease, dragEnd,
            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &dragRelease);
        require(rangeStart > 100 && rangeEnd < 700 && rangeEnd > rangeStart,
                "dragging the overview did not activate the selected time range");
        require(rangeAnchor == 1,
                "a rightward timeline selection did not keep its start fixed");
        const quint64 originalRangeStart = rangeStart;
        const quint64 originalRangeEnd = rangeEnd;

        const QPoint reverseDragStart(overview->width() * 4 / 5,
                                      overview->height() - 3);
        const QPoint reverseDragEnd(overview->width() * 3 / 5,
                                    overview->height() - 3);
        QMouseEvent reverseDragPress(
            QEvent::MouseButtonPress, reverseDragStart,
            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &reverseDragPress);
        QMouseEvent reverseDragMove(
            QEvent::MouseMove, reverseDragEnd,
            Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &reverseDragMove);
        QMouseEvent reverseDragRelease(
            QEvent::MouseButtonRelease, reverseDragEnd,
            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &reverseDragRelease);
        require(rangeAnchor == 2,
                "a leftward timeline selection did not keep its end fixed");

        timeline.setVisibleRange(originalRangeStart, originalRangeEnd);
        const QPoint resizedStart(dragStart.x() - 60, dragStart.y());
        QMouseEvent resizePress(
            QEvent::MouseButtonPress, dragStart,
            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &resizePress);
        QMouseEvent resizeMove(
            QEvent::MouseMove, resizedStart,
            Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &resizeMove);
        QMouseEvent resizeRelease(
            QEvent::MouseButtonRelease, resizedStart,
            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &resizeRelease);
        require(rangeStart < originalRangeStart
                && std::abs(static_cast<qint64>(rangeEnd)
                            - static_cast<qint64>(originalRangeEnd)) < 3,
                "dragging a selection handle did not resize the time range");
        require(rangeAnchor == 2,
                "dragging the left viewport edge did not keep the end fixed");

        const quint64 leftFixedStart = rangeStart;
        const quint64 rightBeforeResize = rangeEnd;
        timeline.setVisibleRange(leftFixedStart, rightBeforeResize);
        const QPoint resizedEnd(dragEnd.x() + 60, dragEnd.y());
        QMouseEvent rightResizePress(
            QEvent::MouseButtonPress, dragEnd,
            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &rightResizePress);
        QMouseEvent rightResizeMove(
            QEvent::MouseMove, resizedEnd,
            Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &rightResizeMove);
        QMouseEvent rightResizeRelease(
            QEvent::MouseButtonRelease, resizedEnd,
            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &rightResizeRelease);
        require(std::abs(static_cast<qint64>(rangeStart)
                         - static_cast<qint64>(leftFixedStart)) < 3
                && rangeEnd > rightBeforeResize,
                "dragging the right viewport edge did not keep the start fixed");
        require(rangeAnchor == 1,
                "dragging the right viewport edge did not report the fixed start");

        timeline.setVisibleRange(400, 600);
        const QPoint moveStart(timelineX(500), overview->height() / 2);
        const QPoint moveEnd(timelineX(700), overview->height() / 2);
        QMouseEvent movePress(
            QEvent::MouseButtonPress, moveStart,
            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &movePress);
        QMouseEvent moveDrag(
            QEvent::MouseMove, moveEnd,
            Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &moveDrag);
        require(movedStart > 400 && movedEnd > 600
                && movedEnd - movedStart == 200,
                "dragging the viewport box did not pan before mouse release");
        QMouseEvent moveRelease(
            QEvent::MouseButtonRelease, moveEnd,
            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &moveRelease);
        require(movedStart > 400 && movedEnd > 600
                && movedEnd - movedStart == 200,
                "releasing the viewport box changed its panned span");

        QMouseEvent boundaryPress(
            QEvent::MouseButtonPress, moveStart,
            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &boundaryPress);
        QMouseEvent boundaryDrag(
            QEvent::MouseMove, QPoint(0, moveStart.y()),
            Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &boundaryDrag);
        QMouseEvent boundaryRelease(
            QEvent::MouseButtonRelease, QPoint(0, moveStart.y()),
            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(overview, &boundaryRelease);
        require(movedStart == 0 && movedEnd == 200,
                "dragging the viewport box past the beginning did not clamp its span");

        if (argc == 2) {
            table->itemClicked(table->topLevelItem(2), 0);
            timeline.setVisibleRange(movedStart, movedEnd);
            application.processEvents();
            require(timeline.grab().save(QString::fromLocal8Bit(argv[1])),
                    "unable to save annotation timeline test image");
        }

        std::vector<AnnotationTimelineEntry> manyChannelEntries;
        for (int channel = 0; channel < 8; ++channel) {
            manyChannelEntries.push_back({
                static_cast<quint64>(100 + channel * 10),
                static_cast<quint64>(101 + channel * 10),
                channel,
                QStringLiteral("Channel %1").arg(channel + 1),
                QStringLiteral("context"),
                QStringLiteral("INS"),
                QString(),
                100e6,
                0.0,
                channel,
            });
        }
        timeline.resize(1100, 210);
        timeline.setAnnotations(std::move(manyChannelEntries), 1000.0, 1000);
        application.processEvents();
        require(!table->isHidden()
                    && table->height() > 0,
                "multi-channel overview squeezed the annotation table away");
        const int compactOverviewHeight = overview->height();
        splitter->setSizes({1000, 1});
        application.processEvents();
        require(overview->height() > compactOverviewHeight,
                "multi-channel overview could not be enlarged with its splitter");

        timeline.setAnnotations({
            {100, 101, 0, "Channel C", "navigation", "INS", "heading update",
             100e6, 0.0, 0},
        }, 1000.0, 1000);
        application.processEvents();
        require(table->topLevelItemCount() == 1
                    && table->topLevelItem(0)->text(7).isEmpty()
                    && table->topLevelItem(0)->text(8).isEmpty(),
                "one-sample INS navigation update was displayed as an interval");

        timeline.setAnnotations({}, 1000.0, 1000);
        require(table->isHidden(),
                "annotation table remained visible after loading an unannotated file");
        require(timeline.findChild<QPushButton *>("nextAnnotationButton")->isHidden()
                    && timeline.findChild<QPushButton *>("clearAnnotationFiltersButton")
                           ->isHidden(),
                "annotation navigation buttons remained visible with no annotations");
        timeline.setAnnotations({
            {100, 100, 0, "Channel A", "calibration", "mc:calibration", "",
             100e6, 0.0, 0},
        }, 1000.0, 1000);
        require(!timeline.findChild<QPushButton *>("nextAnnotationButton")->isHidden()
                    && !timeline.findChild<QPushButton *>("clearAnnotationFiltersButton")
                           ->isHidden(),
                "annotation navigation buttons did not return with annotations");
        timeline.setAnnotations({}, 1000.0, 1000);

        QMainWindow resizeHost;
        resizeHost.resize(900, 700);
        resizeHost.setCentralWidget(new QWidget(&resizeHost));
        auto resizeTimeline = new AnnotationTimeline("Annotations", &resizeHost);
        resizeHost.addDockWidget(Qt::BottomDockWidgetArea, resizeTimeline);
        resizeTimeline->setAnnotations({
            {100, 101, 0, "Channel C", "navigation", "INS", "heading update",
             100e6, 0.0, 0},
        }, 1000.0, 1000);
        resizeHost.show();
        application.processEvents();
        resizeHost.resizeDocks({resizeTimeline}, {200}, Qt::Vertical);
        application.processEvents();
        auto dockHandle = resizeTimeline->findChild<QWidget *>(
            "annotationDockResizeHandle");
        require(dockHandle != nullptr,
                "annotation pane did not provide an explicit resize grip");
        const int initialHeight = resizeTimeline->height();
        const QPoint localPress(dockHandle->width() / 2,
                                dockHandle->height() / 2);
        const QPoint globalPress = dockHandle->mapToGlobal(localPress);
        const QPoint globalMove = globalPress - QPoint(0, 150);
        QMouseEvent dockPress(
            QEvent::MouseButtonPress, QPointF(localPress), QPointF(localPress),
            QPointF(globalPress), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent dockMove(
            QEvent::MouseMove, QPointF(localPress - QPoint(0, 150)),
            QPointF(localPress - QPoint(0, 150)), QPointF(globalMove),
            Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent dockRelease(
            QEvent::MouseButtonRelease, QPointF(localPress - QPoint(0, 150)),
            QPointF(localPress - QPoint(0, 150)), QPointF(globalMove),
            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        dockMove.setAccepted(false);
        QApplication::sendEvent(dockHandle, &dockPress);
        QApplication::sendEvent(dockHandle, &dockMove);
        QApplication::sendEvent(dockHandle, &dockRelease);
        application.processEvents();
        require(dockMove.isAccepted(),
                "annotation pane resize grip did not handle the drag");
        if (QApplication::platformName() != QStringLiteral("offscreen")) {
            require(resizeTimeline->height() >= initialHeight + 100,
                    "dragging the annotation pane resize grip did not enlarge it");
        }

        resizeTimeline->setFloating(true);
        application.processEvents();
        require(resizeTimeline->isFloating(),
                "annotation pane could not be undocked");
        require((resizeTimeline->windowFlags() & Qt::WindowType_Mask)
                    == Qt::Window
                    && resizeTimeline->windowFlags().testFlag(
                        Qt::WindowMaximizeButtonHint),
                "undocked annotations did not become a normal maximizable window");
        require(dockHandle->isHidden(),
                "dock-only resize grip remained visible while undocked");
        QMouseEvent titleDoubleClick(
            QEvent::MouseButtonDblClick, QPointF(20, 8),
            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(resizeTimeline, &titleDoubleClick);
        application.processEvents();
        require(resizeTimeline->isFloating() && resizeTimeline->isMaximized(),
                "double-clicking an undocked annotation title did not maximize it");
        resizeTimeline->setFloating(false);
        application.processEvents();
        require(!dockHandle->isHidden(),
                "annotation resize grip was not restored after redocking");
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
