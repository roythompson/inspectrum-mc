/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrogramcontrols.h"

#include <QApplication>
#include <QDockWidget>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QScrollArea>
#include <QToolButton>
#include <QAction>

#include <iostream>
#include <limits>
#include <stdexcept>

static void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    try {
        QMainWindow window;
        window.resize(1000, 800);
        window.setCentralWidget(new QWidget(&window));
        auto controls = new SpectrogramControls(QStringLiteral("Controls"), &window);
        window.addDockWidget(Qt::LeftDockWidgetArea, controls);
        controls->setCollectionChannels({
            QStringLiteral("vita49_stream_feed0000 | Stream 0xFEED0000 | ADRV1 lane 1"),
            QStringLiteral("vita49_stream_feed0001 | Stream 0xFEED0001 | ADRV1 lane 2"),
        });
        controls->setFrequencyInformation(true, 2400000000.0, true);
        controls->setHoverPosition(
            1230976, 0.020035416667, 2407800000.0,
            QStringLiteral("2026-08-14T02:32:05.09488523763Z"), true, -42.26);
        window.show();
        application.processEvents();
        window.resizeDocks({controls}, {240}, Qt::Horizontal);
        application.processEvents();
        if (controls->width() > 260) {
            std::cerr << "controls width=" << controls->width()
                      << " minimumSizeHint=" << controls->minimumSizeHint().width()
                      << std::endl;
        }
        require(controls->width() <= 260,
                "long channel or hover text prevented narrowing the controls dock");

        auto metadataButton = controls->findChild<QToolButton *>("metadataButton");
        require(metadataButton != nullptr
                    && metadataButton->parentWidget() == controls->sampleRate->parentWidget()
                    && metadataButton->geometry().center().y()
                        > controls->sampleRate->geometry().top()
                    && metadataButton->geometry().center().y()
                        < controls->sampleRate->geometry().bottom()
                    && metadataButton->geometry().left()
                        >= controls->sampleRate->geometry().right(),
                "metadata button was not placed beside the sample rate");
        require(!metadataButton->isEnabled(),
                "metadata button was enabled before any metadata was available");
        QAction metadataAction(QStringLiteral("Metadata"), &window);
        metadataAction.setCheckable(true);
        metadataAction.setEnabled(false);
        controls->setMetadataAction(&metadataAction);
        require(!metadataButton->isEnabled(),
                "metadata button was enabled while its panel was unavailable");
        metadataAction.setEnabled(true);
        require(metadataButton->isEnabled(),
                "metadata button did not follow the panel becoming available");
        metadataButton->click();
        require(metadataAction.isChecked(),
                "clicking the metadata button did not open the panel");

        auto hoverTime = controls->findChild<QLabel *>("hoverTimeValue");
        auto hoverFrequency = controls->findChild<QLabel *>("hoverFrequencyValue");
        require(hoverTime != nullptr && hoverFrequency != nullptr
                    && hoverTime->width() >= 100
                    && hoverFrequency->width() >= 100
                    && hoverTime->text().contains("0.020035416667")
                    && hoverFrequency->text() == "2407.800000 MHz",
                "narrow controls collapsed or failed to update hover readouts");
        auto hoverPower = controls->findChild<QLabel *>("hoverPowerValue");
        require(hoverPower != nullptr && hoverPower->text() == "-42.3 dB",
                "the hover power was not shown in dB");
        controls->setHoverPosition(1230976, 0.020035416667, 2407800000.0, QString(), true,
                                   std::numeric_limits<double>::quiet_NaN());
        require(hoverPower->text() == "—",
                "an unknown hover power was not shown as a dash");
        controls->setHoverPosition(1230976, 0.020035416667, 2407800000.0, QString(), true,
                                   -42.26);
        controls->setHoverPosition(0, 0.0, 0.0, QString(), false,
                                   std::numeric_limits<double>::quiet_NaN());
        require(hoverPower->text() == "—",
                "leaving the spectrogram did not clear the hover power");
        auto absoluteFrequency = controls->findChild<QCheckBox *>(
            "absoluteFrequencyCheckBox");
        require(absoluteFrequency != nullptr,
                "absolute-frequency control was not available");
        absoluteFrequency->setChecked(false);
        controls->setHoverPosition(1230976, 0.020035416667, 7800000.0,
                                   QString(), true, -42.26);
        require(hoverFrequency->text() == "+7.800000 MHz",
                "relative hover frequency was not displayed as a signed offset");

        controls->setCollectionChannels({
            QStringLiteral("Channel A"), QStringLiteral("Channel B"),
            QStringLiteral("Channel C"),
        });
        auto channelList = controls->findChild<QListWidget *>("collectionChannelList");
        require(channelList != nullptr && channelList->count() == 3
                    && channelList->dragDropMode() == QAbstractItemView::InternalMove,
                "collection channels were not shown as a draggable list");
        QList<int> emittedOrder;
        QObject::connect(controls, &SpectrogramControls::collectionChannelOrderChanged,
                         [&emittedOrder](const QList<int> &order) { emittedOrder = order; });
        channelList->insertItem(0, channelList->takeItem(2));
        require(emittedOrder == QList<int>({2, 0, 1}),
                "moving a channel in the list did not report the new order");

        emittedOrder.clear();
        controls->setCollectionChannelOrder({1, 2, 0});
        require(channelList->item(0)->text() == "Channel B"
                    && channelList->item(2)->text() == "Channel A"
                    && emittedOrder.isEmpty(),
                "an order applied from the spectrogram was not shown or was echoed back");

        int toggledChannel = -1;
        bool toggledVisible = true;
        QObject::connect(controls, &SpectrogramControls::collectionChannelVisibilityChanged,
                         [&](int channel, bool visible) {
                             toggledChannel = channel;
                             toggledVisible = visible;
                         });
        channelList->item(0)->setCheckState(Qt::Unchecked);
        require(toggledChannel == 1 && !toggledVisible,
                "unchecking a reordered list row hid the wrong channel");

        auto bottomDock = new QDockWidget(QStringLiteral("Annotations"), &window);
        auto bottomContents = new QWidget(bottomDock);
        bottomContents->setMinimumSize(0, 0);
        bottomContents->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        bottomDock->setWidget(bottomContents);
        window.addDockWidget(Qt::BottomDockWidgetArea, bottomDock);
        auto scrollArea = controls->findChild<QScrollArea *>("controlsScrollArea");
        require(scrollArea != nullptr
                    && scrollArea->verticalScrollBarPolicy()
                        == Qt::ScrollBarAsNeeded,
                "controls were not placed in a vertical scroll area");
        window.resizeDocks({bottomDock}, {600}, Qt::Vertical);
        application.processEvents();
        require(bottomDock->height() >= 500,
                "open controls still limited the bottom annotation dock height");
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
