/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "sigmfcollection.h"
#include "sigmfextension.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

static quint64 collectionUInt(const QJsonObject &object, const QString &key,
                              quint64 defaultValue = 0, bool required = false)
{
    if (!object.contains(key)) {
        if (required)
            throw std::runtime_error(QString("Missing integer field %1").arg(key).toStdString());
        return defaultValue;
    }
    const auto value = object.value(key);
    if (value.isString()) {
        bool ok = false;
        auto result = value.toString().toULongLong(&ok);
        if (ok)
            return result;
    } else if (value.isDouble()) {
        const double number = value.toDouble();
        if (std::isfinite(number) && number >= 0 && std::floor(number) == number
            && number <= 9007199254740991.0)
            return static_cast<quint64>(number);
    }
    throw std::runtime_error(QString("Field %1 is not an exact collection-local integer").arg(key).toStdString());
}

static QByteArray readFile(const QString &filename)
{
    QFile file(filename);
    if (!file.open(QFile::ReadOnly))
        throw std::runtime_error(QString("Unable to open %1: %2").arg(filename, file.errorString()).toStdString());
    return file.readAll();
}

static QJsonObject parseObject(const QByteArray &contents, const QString &filename)
{
    QJsonParseError error;
    auto document = QJsonDocument::fromJson(contents, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        throw std::runtime_error(
            QString("Invalid JSON in %1: %2").arg(filename, error.errorString()).toStdString());
    return document.object();
}

SigMFCollection SigMFCollection::open(const QString &filename)
{
    SigMFCollection result;
    QFileInfo collectionInfo(filename);
    const auto root = parseObject(readFile(filename), filename);
    if (root.size() != 1 || !root.value("collection").isObject())
        throw std::runtime_error("SigMF Collection must contain only a top-level collection object");
    const auto collection = root.value("collection").toObject();
    if (!collection.value("core:version").isString())
        throw std::runtime_error("SigMF Collection does not declare core:version");
    if (!collection.value("core:streams").isArray())
        throw std::runtime_error("SigMF Collection does not contain a core:streams array");

    const auto streams = collection.value("core:streams").toArray();
    if (streams.isEmpty())
        throw std::runtime_error("SigMF Collection contains no recordings");

    quint64 calculatedLength = 0;
    for (const auto &streamValue : streams) {
        QJsonObject streamObject;
        QString basename;
        QString expectedHash;
        if (streamValue.isObject()) {
            streamObject = streamValue.toObject();
            basename = streamObject.value("name").toString();
            expectedHash = streamObject.value("hash").toString().toLower();
        } else if (streamValue.isArray()) {
            const auto tuple = streamValue.toArray();
            if (tuple.size() == 2) {
                basename = tuple[0].toString();
                expectedHash = tuple[1].toString().toLower();
            }
        } else {
            throw std::runtime_error("Collection streams must be Recording objects or [name, hash] tuples");
        }
        if (basename.isEmpty() || expectedHash.isEmpty())
            throw std::runtime_error("Each Collection recording reference requires name and hash");

        const QString metaFilename = collectionInfo.dir().filePath(basename + ".sigmf-meta");
        const auto metaContents = readFile(metaFilename);
        const auto actualHash = QString::fromLatin1(
            QCryptographicHash::hash(metaContents, QCryptographicHash::Sha512).toHex());
        if (actualHash != expectedHash)
            throw std::runtime_error(
                QString("Metadata SHA-512 mismatch for %1 (expected %2, got %3)")
                    .arg(basename, expectedHash, actualHash).toStdString());

        const auto metadata = parseObject(metaContents, metaFilename);
        if (!metadata.value("global").isObject())
            throw std::runtime_error(QString("Recording %1 has no global metadata").arg(basename).toStdString());
        const auto global = metadata.value("global").toObject();
        const double rate = global.value("core:sample_rate").toDouble();
        if (!(rate > 0))
            throw std::runtime_error(QString("Collection recording %1 has no valid sample rate").arg(basename).toStdString());
        if (result.recordings.empty()) {
            result.sampleRate = rate;
        } else if (result.sampleRate != rate) {
            throw std::runtime_error("Collection recordings must have equal sample rates");
        }

        const quint64 offset = collectionUInt(global, "core:offset", 0);
        if (streamObject.contains(SigMFExtension::key("offset"))
            && collectionUInt(streamObject, SigMFExtension::key("offset")) != offset)
            throw std::runtime_error(QString("Collection offset disagrees with %1 metadata").arg(basename).toStdString());

        auto source = std::make_shared<InputSource>();
        // Each recording's adapter validates and decodes its datatype into
        // complex float samples before collection alignment.
        source->openFile(metaFilename.toUtf8().constData());
        source->setCollectionReference(filename, basename);
        if (source->count() > std::numeric_limits<size_t>::max() - offset)
            throw std::runtime_error("Collection timeline exceeds this platform's addressable sample range");
        calculatedLength = std::max(calculatedLength, offset + source->count());

        auto field = [&streamObject, &global](const QString &name) {
            const auto collectionValue = streamObject.value(name).toString();
            return collectionValue.isEmpty() ? global.value(name).toString() : collectionValue;
        };
        QString role = field(SigMFExtension::key("antenna_role"));
        QString roleLabel = field(SigMFExtension::key("antenna_role_label"));
        QString streamIdHex = field(SigMFExtension::key("stream_id_hex"));
        QString label = roleLabel.isEmpty() ? (role.isEmpty() ? basename : role) : roleLabel;
        if (!streamIdHex.isEmpty())
            label += " | Stream " + streamIdHex;
        if (global.contains(SigMFExtension::key("adrv")) && global.contains(SigMFExtension::key("lane")))
            label += QString(" | ADRV%1 lane %2")
                .arg(global.value(SigMFExtension::key("adrv")).toInt())
                .arg(global.value(SigMFExtension::key("lane")).toInt());

        SigMFRecording recording;
        recording.basename = basename;
        recording.role = role;
        recording.label = label;
        recording.streamIdHex = streamIdHex;
        recording.collectionOffset = offset;
        recording.source = std::move(source);
        result.recordings.push_back(std::move(recording));
    }

    result.timelineLength = collectionUInt(collection, SigMFExtension::key("timeline_length"), calculatedLength);
    if (result.timelineLength < calculatedLength)
        throw std::runtime_error("Collection timeline is shorter than one or more referenced recordings");
    if (result.timelineLength > std::numeric_limits<size_t>::max())
        throw std::runtime_error("Collection timeline exceeds this platform's addressable sample range");
    for (auto &recording : result.recordings) {
        recording.alignedSource = std::make_shared<AlignedSampleSource>(
            recording.source, static_cast<size_t>(recording.collectionOffset),
            static_cast<size_t>(result.timelineLength));
    }
    return result;
}
