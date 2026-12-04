/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QDockWidget>
#include <QJsonObject>
#include <QString>
#include <vector>

class QTreeWidget;

struct MetadataRecording
{
    QString label;
    // Empty for files that have no .sigmf-meta.
    QJsonObject metadata;
};

// Read-only tree of every key in each recording's SigMF global and captures.
class MetadataPanel : public QDockWidget
{
    Q_OBJECT

public:
    MetadataPanel(const QString &title, QWidget *parent);
    void setRecordings(const std::vector<MetadataRecording> &recordings);

private:
    QTreeWidget *tree;

    void copySelectedValue();
};
