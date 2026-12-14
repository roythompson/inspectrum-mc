/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrogramcolormap.h"

std::array<QRgb, 256> spectrogramColormap(const QColor &tint)
{
    std::array<QRgb, 256> colormap{};
    for (int index = 0; index < 256; ++index) {
        const float p = static_cast<float>(index) / 256.0f;
        if (tint.isValid()) {
            colormap[index] = QColor::fromHsvF(
                tint.hsvHueF(), tint.hsvSaturationF(), tint.valueF() * (1.0f - p)).rgba();
        } else {
            colormap[index] = QColor::fromHsvF(p * 0.83f, 1.0, 1.0 - p).rgba();
        }
    }
    return colormap;
}
