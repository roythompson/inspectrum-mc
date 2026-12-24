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

#include <complex>
#include <limits>
#include <memory>
#include "abstractsamplesource.h"

#include "util.h"
#include <QString>
#include <QObject>

class Annotation
{
public:
    range_t<size_t> sampleRange;
    range_t<double> frequencyRange;
    QString label;
    QString comment;
    QString event;
    double centerFrequency;
    QString utcTime;
    size_t packetSample;
    QString packetUtcTime;
    // Set on annotations drawn in inspectrum-mc, the only ones it edits; -1 otherwise.
    int manualId = -1;
    // The file's own colour text for this annotation (<namespace>:color), empty when it has none;
    // kept as text so loading needs only Qt Core.
    QString color;
    // The file's transmitter id for this annotation (<namespace>:tx_id), empty when it has none.
    QString transmitterId;
    QString protocol;
    QString rfChannel;
    QString receiverId;
    QString advertiser;
    QString accessAddress;

    Annotation(range_t<size_t> sampleRange, range_t<double>frequencyRange, QString label,
               QString comment, QString event = QString(), double centerFrequency = 0.0,
               QString utcTime = QString(),
               size_t packetSample = std::numeric_limits<size_t>::max(),
               QString packetUtcTime = QString())
      : sampleRange(sampleRange), frequencyRange(frequencyRange), label(label),
        comment(comment), event(event), centerFrequency(centerFrequency),
        utcTime(utcTime),
        packetSample(packetSample == std::numeric_limits<size_t>::max()
                         ? sampleRange.minimum : packetSample),
        packetUtcTime(packetUtcTime) {}
};

template<typename T>
class SampleSource : public AbstractSampleSource
{
protected:
    double frequency = 0.0;

public:
    virtual ~SampleSource() {};

    virtual std::unique_ptr<T[]> getSamples(size_t start, size_t length) = 0;
    virtual void invalidateEvent() { };
    virtual size_t count() = 0;
    virtual double rate() = 0;
    virtual float relativeBandwidth() = 0;
    std::vector<Annotation> annotationList;
    std::type_index sampleType() override;
    virtual bool realSignal() { return false; };
    virtual bool hasFrequencyInformation() const { return false; }
    virtual bool centerFrequencyRange(double &minimumHz, double &maximumHz) const {
        (void)minimumHz;
        (void)maximumHz;
        return false;
    }
    virtual QString utcTimeAt(size_t sample) const {
        (void)sample;
        return QString();
    }
    double getFrequency();
    virtual double centerFrequencyAt(size_t sample) {
        (void)sample;
        return frequency;
    }
};
