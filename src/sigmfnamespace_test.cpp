/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "sigmfnamespace.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

QJsonObject recordingWithAnnotation(const QJsonObject &annotationFields)
{
    QJsonObject annotation{{"core:sample_start", 0}, {"core:sample_count", 10}};
    for (auto field = annotationFields.begin(); field != annotationFields.end(); ++field)
        annotation[field.key()] = field.value();
    return QJsonObject{
        {"global", QJsonObject{{"core:version", "1.2.6"}, {"core:datatype", "ci16_le"}}},
        {"captures", QJsonArray{QJsonObject{{"core:sample_start", 0}}}},
        {"annotations", QJsonArray{annotation}},
    };
}

void writeJson(const QString &filename, const QJsonObject &root)
{
    QFile file(filename);
    if (!file.open(QFile::WriteOnly))
        throw std::runtime_error("unable to write a test file");
    file.write(QJsonDocument(root).toJson());
}

void test_a_recording_using_another_namespace_suggests_it()
{
    const QJsonObject recording = recordingWithAnnotation({{"gungnir:color", "#00c853"}, {"gungnir:event", "frame"}});

    const QString suggested = SigMFExtension::suggestedNamespace({recording}, QStringLiteral("mc"));

    require(suggested == "gungnir", "a recording's own namespace was not suggested");
}

void test_nothing_is_suggested_when_the_current_namespace_is_in_use()
{
    const QJsonObject both = recordingWithAnnotation({{"mc:event", "frame"}, {"gungnir:color", "#00c853"}});
    const QJsonObject theirs = recordingWithAnnotation({{"gungnir:color", "#00c853"}});

    require(SigMFExtension::suggestedNamespace({both}, QStringLiteral("mc")).isEmpty(),
            "a namespace was suggested though the file uses the current one");
    require(SigMFExtension::suggestedNamespace({theirs}, QStringLiteral("gungnir")).isEmpty(),
            "the namespace already in use was suggested");
}

void test_a_namespace_without_fields_this_app_reads_is_not_suggested()
{
    QJsonObject recording = recordingWithAnnotation({{"antenna:gain", 3}});
    QJsonObject global = recording["global"].toObject();
    global["core:extensions"] = QJsonArray{QJsonObject{{"name", "antenna"}, {"version", "1.0.0"}}};
    recording["global"] = global;

    require(SigMFExtension::suggestedNamespace({recording}, QStringLiteral("mc")).isEmpty(),
            "a namespace holding no field this app reads was suggested");
}

void test_the_most_used_namespace_across_files_and_sections_wins()
{
    // b leads in annotations (2 to 1); a leads once captures and global count too (3 to 2).
    QJsonObject first = recordingWithAnnotation({{"b:color", "#fff"}, {"b:lane", 1}});
    QJsonObject captureFields{{"core:sample_start", 0}, {"a:offset", 5}};
    first["captures"] = QJsonArray{captureFields};
    QJsonObject second = recordingWithAnnotation({{"a:event", "x"}});
    QJsonObject global = second["global"].toObject();
    global["a:adrv"] = 1;
    second["global"] = global;

    const QString suggested = SigMFExtension::suggestedNamespace({first, second}, QStringLiteral("mc"));

    require(suggested == "a", "the namespace on the most fields across the files did not win");
}

void test_a_recordings_metadata_is_found_from_either_file()
{
    QTemporaryDir directory;
    writeJson(directory.filePath("rec.sigmf-meta"), recordingWithAnnotation({{"gungnir:color", "#fff"}}));

    const auto fromMeta = SigMFExtension::metadataOf(directory.filePath("rec.sigmf-meta"));
    const auto fromData = SigMFExtension::metadataOf(directory.filePath("rec.sigmf-data"));

    require(fromMeta.size() == 1 && fromMeta[0].contains("annotations"), "the recording's metadata was not read");
    require(fromData.size() == 1 && fromData[0] == fromMeta[0], "the data file did not lead to its metadata");
}

void test_a_collections_metadata_includes_each_recording()
{
    QTemporaryDir directory;
    writeJson(directory.filePath("a.sigmf-meta"), recordingWithAnnotation({{"gungnir:color", "#fff"}}));
    writeJson(directory.filePath("b.sigmf-meta"), recordingWithAnnotation({{"gungnir:event", "x"}}));
    writeJson(directory.filePath("set.sigmf-collection"),
              QJsonObject{{"collection", QJsonObject{
                  {"core:version", "1.2.6"},
                  {"core:streams", QJsonArray{QJsonObject{{"name", "a"}, {"hash", "00"}},
                                              QJsonArray{"b", "00"}}},
              }}});

    const auto metadata = SigMFExtension::metadataOf(directory.filePath("set.sigmf-collection"));

    require(metadata.size() == 3, "a collection did not bring its own and both recordings' metadata");
    require(SigMFExtension::suggestedNamespace(metadata, QStringLiteral("mc")) == "gungnir",
            "the collection's recordings' namespace was not suggested");
}

void test_other_and_unreadable_files_bring_no_metadata()
{
    QTemporaryDir directory;
    QFile raw(directory.filePath("capture.cfile"));
    raw.open(QFile::WriteOnly);
    raw.write(QByteArray(64, '\0'));
    raw.close();
    QFile broken(directory.filePath("broken.sigmf-meta"));
    broken.open(QFile::WriteOnly);
    broken.write("{ not json");
    broken.close();

    require(SigMFExtension::metadataOf(directory.filePath("capture.cfile")).empty(), "a raw file brought metadata");
    require(SigMFExtension::metadataOf(directory.filePath("broken.sigmf-meta")).empty(),
            "unreadable metadata was returned");
    require(SigMFExtension::metadataOf(directory.filePath("missing.sigmf-meta")).empty(),
            "a missing file brought metadata");
}

void test_the_field_list_names_every_field_read()
{
    const QStringList &names = SigMFExtension::fieldNames();

    for (const char *name : {"adrv", "antenna_role", "antenna_role_label", "color", "datetime", "event", "gps",
                             "gps_status", "ins", "lane", "offset", "packet_datetime", "stream_id_hex",
                             "timeline_length", "tx_id", "rx_id", "protocol", "subprotocol", "channel",
                             "advertiser_address", "access_address", "vrt_state_event_indicators"})
        require(names.contains(QString::fromLatin1(name)), "a field this app reads was missing from the list");
}

} // namespace

int main()
{
    try {
        test_a_recording_using_another_namespace_suggests_it();
        test_nothing_is_suggested_when_the_current_namespace_is_in_use();
        test_a_namespace_without_fields_this_app_reads_is_not_suggested();
        test_the_most_used_namespace_across_files_and_sections_wins();
        test_a_recordings_metadata_is_found_from_either_file();
        test_a_collections_metadata_includes_each_recording();
        test_other_and_unreadable_files_bring_no_metadata();
        test_the_field_list_names_every_field_read();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
