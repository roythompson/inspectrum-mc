/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <complex>
#include <memory>
#include <vector>

#include "samplesource.h"

namespace TimelineMagnitude {

std::vector<float> summarize(
    const std::shared_ptr<SampleSource<std::complex<float>>> &source,
    size_t timelineSamples, size_t binCount = 2048,
    size_t maximumSamplesPerBin = 8192);

}
