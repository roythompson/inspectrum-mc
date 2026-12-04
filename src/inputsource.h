/*
 *  Copyright (C) 2015, Mike Walters <mike@flomp.net>
 *  Copyright (C) 2015, Jared Boone <jared@sharebrained.com>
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

#include <complex>
#include <vector>
#include <QFile>
#include <QJsonObject>
#include <QString>
#include "samplesource.h"

class SampleAdapter {
public:
    virtual size_t sampleSize() = 0;
    virtual void copyRange(const void* const src, size_t start, size_t length, std::complex<float>* const dest) = 0;
    virtual ~SampleAdapter() { };
};

class InputSource : public SampleSource<std::complex<float>>
{
private:
    struct CaptureFrequency {
        quint64 sample;
        double frequency;
        QString utcTime;
    };

    struct UtcTimeAnchor {
        size_t sample;
        qint64 unixSeconds;
        qint64 fractionalPicoseconds;
    };

    QFile *inputFile = nullptr;
    size_t sampleCount = 0;
    double sampleRate = 0.0;
    uchar *mmapData = nullptr;
    std::unique_ptr<SampleAdapter> sampleAdapter;
    std::string _fmt;
    QString _datatype;
    QJsonObject _metadata;
    bool _realSignal = false;
    quint64 _collectionOffset = 0;
    std::vector<CaptureFrequency> captureFrequencies;
    std::vector<UtcTimeAnchor> utcTimeAnchors;
    std::vector<Annotation> collectionAnnotations;
    QString metaFilename;
    QString collectionFilename;
    QString collectionBasename;
    bool annotationsChanged = false;
    int nextManualId = 0;

    QJsonObject readMetaData(const QString &filename);
    bool sampleAtUtcTime(const QString &utcTime, qint64 &sample) const;

public:
    InputSource();
    ~InputSource();
    void cleanup();
    void openFile(const char *filename);
    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t length);
    size_t count() {
        return sampleCount;
    };
    void setSampleRate(double rate);
    void setFormat(std::string fmt);
    QString datatype() const { return _datatype; }
    // The parsed .sigmf-meta; empty for files without one.
    QJsonObject metadata() const { return _metadata; }
    quint64 collectionOffset() const { return _collectionOffset; }
    const std::vector<Annotation> &annotationsBeforeRecording() const {
        return collectionAnnotations;
    }
    double rate();
    double centerFrequencyAt(size_t sample) override;
    QString utcTimeAt(size_t sample) const override;
    bool hasFrequencyInformation() const override {
        return !captureFrequencies.empty();
    }
    bool centerFrequencyRange(double &minimumHz,
                              double &maximumHz) const override;
    bool realSignal() {
        return _realSignal;
    };

    // Positions are samples within this recording; frequencies are absolute Hz.
    // Returns the new annotation's manualId.
    int addManualAnnotation(size_t sampleStart, size_t sampleCount, double lowerHz,
                            double upperHz, const QString &label, const QString &comment);
    bool updateManualAnnotation(int id, const QString &label, const QString &comment);
    bool removeManualAnnotation(int id);
    bool setManualAnnotationExtent(int id, size_t sampleStart, size_t sampleCount,
                                   double lowerHz, double upperHz);
    bool canSaveAnnotations() const { return !metaFilename.isEmpty(); }
    bool hasUnsavedAnnotations() const { return annotationsChanged; }
    // Writes the .sigmf-meta, keeping the original as .sigmf-meta.bak, and
    // updates the recording's hash in its collection. Throws std::runtime_error.
    void saveAnnotations();
    // Set when this recording was opened through a .sigmf-collection.
    void setCollectionReference(const QString &collectionFilename, const QString &basename);
    float relativeBandwidth() {
        return 1;
    }
};
