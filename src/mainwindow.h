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

#include <QMainWindow>
#include <QSet>
#include <QScrollArea>
#include <QStringList>
#include "annotationtimeline.h"
#include "metadatapanel.h"
#include "periodogrampanel.h"

class Spectrum3DPanel;
#include "spectrogramcontrols.h"
#include "plotview.h"
#include "sigmfcollection.h"

class QMenu;
class QCloseEvent;
class QShowEvent;

class MainWindow : public QMainWindow, Subscriber
{
    Q_OBJECT

public:
    MainWindow();

public slots:
    void openFile(QString fileName);
    void openFiles(QStringList fileNames);
    void addFiles(QStringList fileNames);
    void setSampleRate(QString rate);
    void setSampleRate(double rate);
    void setFormat(QString fmt);
    void invalidateEvent() override;

protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    SpectrogramControls *dock;
    AnnotationTimeline *annotationTimeline;
    MetadataPanel *metadataPanel;
    PeriodogramPanel *periodogramPanel;
    // Null when the build has no 3D spectrum panel.
    Spectrum3DPanel *spectrum3DPanel = nullptr;
    QAction *sideBySideAction = nullptr;
    PlotView *plots;
    std::shared_ptr<InputSource> input;
    std::vector<std::shared_ptr<InputSource>> looseInputs;
    QStringList looseInputLabels;
    // Namespaces suggested and turned down this session, so they aren't offered again.
    QSet<QString> declinedNamespaces;
    std::unique_ptr<SigMFCollection> collection;
    std::string formatOverride;
    QMenu *recentFilesMenu = nullptr;
    QStringList recentFiles;
    int preferredAnnotationDockHeight = 210;
    bool initialWindowSizeApplied = false;
    std::vector<PlotChannel> currentChannels;
    QAction *saveAnnotationsAction = nullptr;

    void setupFileMenu();
    void showAddFilesDialog();
    void updateRecentFilesMenu();
    void addRecentFile(const QString &fileName);
    void updateAnnotationTimeline(const std::vector<PlotChannel> &channels,
                                  double rate, size_t totalSamples);
    void applyInitialDockSizes();
    void updateMetadataPanel(const std::vector<std::shared_ptr<InputSource>> &sources,
                             const QStringList &labels);
    void updatePeriodogramPanel(const std::vector<PlotChannel> &channels, double rate);
    std::vector<AnnotationTimelineEntry> annotationTimelineEntries(
        const std::vector<PlotChannel> &channels) const;

    std::shared_ptr<InputSource> inputForChannel(int channel) const;
    // Where a channel's recording starts on the collection timeline.
    quint64 channelOffset(int channel) const;
    std::vector<std::shared_ptr<InputSource>> loadedInputs() const;
    QString annotationDialogTitle(const QString &title, int channel) const;
    void addDrawnAnnotation(int channel, quint64 sampleStart, quint64 sampleEnd,
                            double lowerHz, double upperHz);
    void editAnnotation(int channel, int annotationIndex);
    void deleteAnnotation(int channel, int annotationIndex);
    void changeAnnotationExtent(int channel, int annotationIndex, quint64 sampleStart,
                                quint64 sampleEnd, double lowerHz, double upperHz);
    void moveAnnotationToChannel(int fromChannel, int annotationIndex, int toChannel,
                                 quint64 sampleStart, quint64 sampleEnd,
                                 double lowerHz, double upperHz);
    void refreshAnnotations();
    bool hasUnsavedAnnotations() const;
    bool saveAnnotations();
    // Asks whether to save unsaved annotations; false means the user cancelled.
    bool confirmUnsavedAnnotations();
    // Before reading files: offer the extension namespace they use, when it isn't the one being read.
    void offerSuggestedNamespace(const QStringList &fileNames);
    void updateSaveAnnotationsAction();
};
