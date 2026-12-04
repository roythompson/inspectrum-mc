/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "metadatapanel.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QLocale>
#include <QTreeWidget>
#include <QVariant>

#include <cmath>

namespace {

QString scalarText(const QJsonValue &value)
{
    switch (value.type()) {
    case QJsonValue::String:
        return value.toString();
    case QJsonValue::Bool:
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    case QJsonValue::Null:
        return QStringLiteral("null");
    case QJsonValue::Double: {
        // Qt 6 keeps JSON integers as qint64; going through double would round
        // values above 2^53.
        const QVariant variant = value.toVariant();
        if (variant.userType() == QMetaType::LongLong)
            return QString::number(variant.toLongLong());
        const double number = value.toDouble();
        if (std::floor(number) == number && std::abs(number) < 9007199254740992.0)
            return QString::number(static_cast<qint64>(number));
        return QString::number(number, 'g', QLocale::FloatingPointShortest);
    }
    default:
        return QString();
    }
}

QString countText(int count, const char *singular, const char *plural)
{
    return QStringLiteral("[%1 %2]")
        .arg(count)
        .arg(QLatin1String(count == 1 ? singular : plural));
}

void addValue(QTreeWidgetItem *parent, const QString &key, const QJsonValue &value)
{
    auto item = new QTreeWidgetItem(parent, {key});
    QString shown;
    QString copied;
    if (value.isObject()) {
        const QJsonObject object = value.toObject();
        shown = countText(object.size(), "key", "keys");
        copied = QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
        for (auto it = object.begin(); it != object.end(); ++it)
            addValue(item, it.key(), it.value());
    } else if (value.isArray()) {
        const QJsonArray array = value.toArray();
        shown = countText(array.size(), "item", "items");
        copied = QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
        for (int index = 0; index < array.size(); ++index)
            addValue(item, QStringLiteral("[%1]").arg(index), array.at(index));
    } else {
        shown = scalarText(value);
        copied = shown;
    }
    item->setText(1, shown);
    item->setToolTip(1, copied);
    item->setData(1, Qt::UserRole, copied);
}

QTreeWidgetItem *addSection(QTreeWidgetItem *recording, const QString &title,
                            const QJsonObject &keys)
{
    auto section = new QTreeWidgetItem(recording, {title});
    for (auto it = keys.begin(); it != keys.end(); ++it)
        addValue(section, it.key(), it.value());
    section->setExpanded(true);
    return section;
}

}

MetadataPanel::MetadataPanel(const QString &title, QWidget *parent)
    : QDockWidget(title, parent)
{
    setObjectName(QStringLiteral("metadataPanel"));
    tree = new QTreeWidget(this);
    tree->setObjectName(QStringLiteral("metadataTree"));
    tree->setColumnCount(2);
    tree->setHeaderLabels({tr("Key"), tr("Value")});
    tree->setUniformRowHeights(true);
    tree->header()->setStretchLastSection(true);
    setWidget(tree);

    auto copyAction = new QAction(tr("Copy Value"), tree);
    copyAction->setObjectName(QStringLiteral("copyMetadataValueAction"));
    copyAction->setShortcut(QKeySequence::Copy);
    copyAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(copyAction, &QAction::triggered, this, &MetadataPanel::copySelectedValue);
    tree->addAction(copyAction);
    tree->setContextMenuPolicy(Qt::ActionsContextMenu);
}

void MetadataPanel::setRecordings(const std::vector<MetadataRecording> &recordings)
{
    tree->clear();
    for (const auto &recording : recordings) {
        auto item = new QTreeWidgetItem(tree, {recording.label});
        if (recording.metadata.isEmpty()) {
            item->setText(1, tr("No SigMF metadata"));
            continue;
        }
        addSection(item, tr("Global"), recording.metadata.value("global").toObject());
        const QJsonArray captures = recording.metadata.value("captures").toArray();
        for (int index = 0; index < captures.size(); ++index) {
            const QJsonObject capture = captures.at(index).toObject();
            const QString sampleStart = scalarText(capture.value("core:sample_start"));
            addSection(item,
                       tr("Capture %1 — sample %2")
                           .arg(index)
                           .arg(sampleStart.isEmpty() ? QStringLiteral("0") : sampleStart),
                       capture);
        }
        item->setExpanded(true);
    }
    tree->resizeColumnToContents(0);
}

void MetadataPanel::copySelectedValue()
{
    const QTreeWidgetItem *item = tree->currentItem();
    if (item && item->data(1, Qt::UserRole).isValid())
        QApplication::clipboard()->setText(item->data(1, Qt::UserRole).toString());
}
