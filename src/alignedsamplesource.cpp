/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "alignedsamplesource.h"

AlignedSampleSource::AlignedSampleSource(std::shared_ptr<InputSource> source,
                                         size_t collectionOffset,
                                         size_t timelineLength)
    : _source(std::move(source)), _collectionOffset(collectionOffset),
      _timelineLength(timelineLength)
{
    frequency = _source->getFrequency();
    refreshAnnotations();
}

void AlignedSampleSource::refreshAnnotations()
{
    annotationList.clear();
    for (const auto &annotation : _source->annotationList) {
        auto shifted = annotation;
        shifted.sampleRange.minimum += _collectionOffset;
        shifted.sampleRange.maximum += _collectionOffset;
        shifted.packetSample += _collectionOffset;
        if (shifted.sampleRange.minimum < _timelineLength)
            annotationList.push_back(shifted);
    }
    for (const auto &annotation : _source->annotationsBeforeRecording()) {
        auto aligned = annotation;
        aligned.packetSample += _collectionOffset;
        if (aligned.sampleRange.minimum < _timelineLength)
            annotationList.push_back(aligned);
    }
}

std::unique_ptr<std::complex<float>[]> AlignedSampleSource::getSamples(size_t start,
                                                                       size_t length)
{
    if (start < _collectionOffset || length > _source->count())
        return nullptr;
    const size_t localStart = start - _collectionOffset;
    if (localStart > _source->count() || length > _source->count() - localStart)
        return nullptr;
    return _source->getSamples(localStart, length);
}
