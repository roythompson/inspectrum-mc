/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QString>

namespace SigMFExtension {

// Set from --sigmf-namespace before any file is opened.
inline QString &prefix()
{
    static QString value = QStringLiteral("mc");
    return value;
}

// Set once the namespace is settled, by --sigmf-namespace or an accepted suggestion; nothing is suggested after.
inline bool &settled()
{
    static bool value = false;
    return value;
}

inline QString key(const QString &name)
{
    return prefix() + QLatin1Char(':') + name;
}

}
