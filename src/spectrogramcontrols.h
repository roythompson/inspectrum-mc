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

#include <QDockWidget>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QLabel>
#include <QList>
#include <QListWidget>
#include <QStringList>
#include <QToolButton>
#include <QVBoxLayout>

#include <vector>

class SpectrogramControls : public QDockWidget
{
    Q_OBJECT

public:
    SpectrogramControls(const QString & title, QWidget * parent);
    void setDefaults();
    void setCollectionChannels(const QStringList &labels,
                               bool preserveSettings = false);
    void clearCollectionChannels();
    void resetTimeZoom();

signals:
    void fftOrZoomChanged(int fftSize, int zoomLevel, int timeDecimation);
    void openFiles(QStringList fileNames);
    void collectionChannelVisibilityChanged(int channel, bool visible);
    // Channel indices from the top of the list to the bottom.
    void collectionChannelOrderChanged(const QList<int> &order);
    void collectionOverlayChanged(bool overlay);
    void collectionOverlayColorizedChanged(bool colorized);
    void collectionOverlayColorModeChanged(int mode);
    void absoluteFrequencyScaleChanged(bool absolute);
    void fixedFrequencyViewChanged(bool fixed);
    void frequencyOverrideChanged(double frequencyHz, bool enabled);

public slots:
    // The button mirrors this action: its text, enabled state and checked state.
    void setMetadataAction(QAction *action);
    void timeSelectionChanged(float time);
    void zoomIn();
    void zoomOut();
    void enableAnnotations(bool enabled);
    void showCollectionChannel(int channel);
    void setCollectionChannelOrder(const QList<int> &order);
    void setHoverPosition(quint64 sample, double timeSeconds,
                          double frequencyHz, QString utcTime, bool valid,
                          double powerDb);
    void setTimeZoomExponent(int exponent);
    void setMinimumTimeZoomExponent(int exponent, int fitDecimation);
    void setFrequencyInformation(bool available, double centerFrequencyHz,
                                 bool selectAbsoluteByDefault);

private slots:
    void fftSizeChanged(int value);
    void zoomLevelChanged(int value);
    void powerMinChanged(int value);
    void powerMaxChanged(int value);
    void fileOpenButtonClicked();
    void cursorsStateChanged(int state);
    void tuneFrequencyChanged(const QString &text);

private:
    QWidget *widget;
    QFormLayout *layout;
    QGroupBox *collectionGroupBox;
    QComboBox *collectionLayoutComboBox;
    QCheckBox *collectionColorizeCheckBox;
    QComboBox *collectionOverlayColorModeComboBox;
    QVBoxLayout *collectionLayout;
    QListWidget *collectionChannelList;
    QList<int> collectionChannelOrder;
    bool updatingCollectionChannelList = false;
    QListWidgetItem *collectionChannelItem(int channel) const;
    QList<int> collectionChannelListOrder() const;
    void collectionChannelListRowsChanged();
    void resizeCollectionChannelList();
    void updateCollectionChannelColors();
    void updateCollectionColorControls();
    void clearCursorLabels();
    void fftOrZoomChanged(void);
    void applyZoomExponent(int exponent);
    void updateZoomLevelLabel(int exponent, bool preview = false);
    int decimationForZoomExponent(int exponent) const;
    int fitZoomExponent = 0;
    int fitTimeDecimation = 1;

public:
    QPushButton *fileOpenButton;
    QLineEdit *sampleRate;
    QToolButton *metadataButton;
    QSlider *fftSizeSlider;
    QSlider *zoomLevelSlider;
    QLabel *zoomLevelLabel;
    QLabel *hoverTimeLabel;
    QLabel *hoverUtcTimeLabel;
    QLabel *hoverFrequencyLabel;
    QLabel *hoverPowerLabel;
    QSlider *powerMaxSlider;
    QSlider *powerMinSlider;
    QCheckBox *cursorsCheckBox;
    QSpinBox *cursorSymbolsSpinBox;
    QLabel *rateLabel;
    QLabel *periodLabel;
    QLabel *symbolRateLabel;
    QLabel *symbolPeriodLabel;
    QCheckBox *scalesCheckBox;
    QCheckBox *absoluteFrequencyCheckBox;
    QCheckBox *fixedFrequencyViewCheckBox;
    QLineEdit *tuneFrequency;
    QCheckBox *annosCheckBox;
    QCheckBox *commentsCheckBox;
};
