/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <complex>
#include <memory>
#include "inputsource.h"

class AlignedSampleSource : public SampleSource<std::complex<float>>
{
public:
    AlignedSampleSource(std::shared_ptr<InputSource> source, size_t collectionOffset,
                        size_t timelineLength);

    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t length) override;
    size_t count() override { return _timelineLength; }
    double rate() override { return _source->rate(); }
    double centerFrequencyAt(size_t sample) override {
        return _source->centerFrequencyAt(
            sample > _collectionOffset ? sample - _collectionOffset : 0);
    }
    float relativeBandwidth() override { return _source->relativeBandwidth(); }
    bool realSignal() override { return _source->realSignal(); }
    bool hasFrequencyInformation() const override {
        return _source->hasFrequencyInformation();
    }
    bool centerFrequencyRange(double &minimumHz,
                              double &maximumHz) const override {
        return _source->centerFrequencyRange(minimumHz, maximumHz);
    }
    QString utcTimeAt(size_t sample) const override {
        if (sample < _collectionOffset
            || sample - _collectionOffset >= _source->count())
            return QString();
        return _source->utcTimeAt(sample - _collectionOffset);
    }
    size_t collectionOffset() const { return _collectionOffset; }
    size_t localCount() const { return _source->count(); }
    // Copies the recording's annotations onto the collection timeline again.
    void refreshAnnotations();

private:
    std::shared_ptr<InputSource> _source;
    size_t _collectionOffset;
    size_t _timelineLength;
};
