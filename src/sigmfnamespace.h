/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <vector>

namespace SigMFExtension {

// The extension fields this app reads, without their namespace: keep in step with SigMFExtension::key() calls.
const QStringList &fieldNames();

// The namespace these files use for fields this app reads, when it isn't current; empty if none.
// The most used wins.
QString suggestedNamespace(const std::vector<QJsonObject> &metadata, const QString &current);

// The metadata opening a file reads: a recording's .sigmf-meta, or a collection's own and each of its recordings'.
// Files that can't be read are left out; opening reports them.
std::vector<QJsonObject> metadataOf(const QString &fileName);

}
