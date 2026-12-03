/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <memory>
#include <vector>
#include <QString>
#include "alignedsamplesource.h"

struct SigMFRecording
{
    QString basename;
    QString role;
    QString label;
    QString streamIdHex;
    quint64 collectionOffset = 0;
    std::shared_ptr<InputSource> source;
    std::shared_ptr<AlignedSampleSource> alignedSource;
};

struct SigMFCollection
{
    double sampleRate = 0.0;
    quint64 timelineLength = 0;
    std::vector<SigMFRecording> recordings;

    static SigMFCollection open(const QString &filename);
};
