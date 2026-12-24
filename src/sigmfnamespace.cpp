/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "sigmfnamespace.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>

namespace SigMFExtension {

namespace {

// Counts each key of the object whose namespace is not core and whose name this app reads.
void countFields(const QJsonObject &object, QHash<QString, int> &counts)
{
    for (auto field = object.begin(); field != object.end(); ++field) {
        const int colon = field.key().indexOf(QLatin1Char(':'));
        if (colon <= 0)
            continue;
        const QString space = field.key().left(colon);
        if (space != QLatin1String("core") && fieldNames().contains(field.key().mid(colon + 1)))
            ++counts[space];
    }
}

void countSection(const QJsonValue &section, QHash<QString, int> &counts)
{
    if (section.isObject())
        countFields(section.toObject(), counts);
    for (const QJsonValue &entry : section.toArray())
        countFields(entry.toObject(), counts);
}

bool readObject(const QString &fileName, QJsonObject &object)
{
    QFile file(fileName);
    if (!file.open(QFile::ReadOnly))
        return false;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return false;
    object = document.object();
    return true;
}

} // namespace

const QStringList &fieldNames()
{
    static const QStringList names{
        QStringLiteral("adrv"),           QStringLiteral("antenna_role"),
        QStringLiteral("antenna_role_label"), QStringLiteral("color"),
        QStringLiteral("datetime"),       QStringLiteral("event"),
        QStringLiteral("gps"),            QStringLiteral("gps_status"),
        QStringLiteral("ins"),            QStringLiteral("lane"),
        QStringLiteral("offset"),         QStringLiteral("packet_datetime"),
        QStringLiteral("stream_id_hex"),  QStringLiteral("timeline_length"), QStringLiteral("tx_id"),
        QStringLiteral("protocol"), QStringLiteral("subprotocol"), QStringLiteral("channel"),
        QStringLiteral("rx_id"), QStringLiteral("advertiser_address"), QStringLiteral("access_address"),
        QStringLiteral("vrt_state_event_indicators"),
    };
    return names;
}

QString suggestedNamespace(const std::vector<QJsonObject> &metadata, const QString &current)
{
    QHash<QString, int> counts;
    for (const QJsonObject &root : metadata) {
        for (const char *section : {"global", "captures", "annotations", "collection"})
            countSection(root.value(QLatin1String(section)), counts);
    }
    if (counts.value(current) > 0)
        return QString();
    QString best;
    for (auto count = counts.begin(); count != counts.end(); ++count) {
        // Alphabetical among equals, so the same files always suggest the same name.
        if (best.isEmpty() || count.value() > counts.value(best)
            || (count.value() == counts.value(best) && count.key() < best))
            best = count.key();
    }
    return best;
}

std::vector<QJsonObject> metadataOf(const QString &fileName)
{
    std::vector<QJsonObject> metadata;
    const QFileInfo info(fileName);
    const QString suffix = info.suffix().toLower();
    QJsonObject root;
    if (suffix == QLatin1String("sigmf-meta") || suffix == QLatin1String("sigmf-data")) {
        if (readObject(info.dir().filePath(info.completeBaseName() + QStringLiteral(".sigmf-meta")), root))
            metadata.push_back(root);
    } else if (suffix == QLatin1String("sigmf-collection") && readObject(fileName, root)) {
        metadata.push_back(root);
        for (const QJsonValue &stream : root.value("collection").toObject().value("core:streams").toArray()) {
            const QString name = stream.isArray() ? stream.toArray().at(0).toString()
                                                  : stream.toObject().value("name").toString();
            QJsonObject recording;
            if (!name.isEmpty() && readObject(info.dir().filePath(name + QStringLiteral(".sigmf-meta")), recording))
                metadata.push_back(recording);
        }
    }
    return metadata;
}

}
