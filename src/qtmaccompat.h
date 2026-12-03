/* Copyright (C) 2026, Roy Thompson
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <Qt>
#include <QVersionNumber>

namespace QtMacCompat {

inline bool needsCocoaImageWorkaround()
{
#ifdef Q_OS_MACOS
    // QTBUG-147602: QImage::toCGImage uses a released CGColorSpace in
    // Qt 6.11.0/6.11.1. Cocoa image conversion affects icons and bitmap cursors.
    static const auto version = QVersionNumber::fromString(QString::fromLatin1(qVersion()));
    return version >= QVersionNumber(6, 11, 0)
        && version < QVersionNumber(6, 11, 2);
#else
    return false;
#endif
}

inline Qt::CursorShape selectionMoveCursorShape()
{
    // Cocoa implements OpenHand using NSCursor directly. SizeAll falls back
    // to a Qt bitmap cursor and enters the broken QImage conversion path.
    return needsCocoaImageWorkaround() ? Qt::OpenHandCursor : Qt::SizeAllCursor;
}

} // namespace QtMacCompat
