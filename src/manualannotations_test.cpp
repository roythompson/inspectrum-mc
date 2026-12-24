/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "alignedsamplesource.h"
#include "inputsource.h"
#include "sigmfcollection.h"
#include "sigmfextension.h"

#include <iostream>
#include <stdexcept>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

QByteArray readBytes(const QString &filename)
{
    QFile file(filename);
    if (!file.open(QFile::ReadOnly))
        throw std::runtime_error("unable to read a test file");
    return file.readAll();
}

void writeBytes(const QString &filename, const QByteArray &contents)
{
    QFile file(filename);
    if (!file.open(QFile::WriteOnly) || file.write(contents) != contents.size())
        throw std::runtime_error("unable to write a test file");
}

QJsonObject readJson(const QString &filename)
{
    return QJsonDocument::fromJson(readBytes(filename)).object();
}

// 100 ci16 samples at 1 kHz tuned to 100 MHz, holding one recorder annotation at sample 50.
QString writeRecording(const QString &directory, const QString &name, int offset = 0)
{
    writeBytes(directory + "/" + name + ".sigmf-data", QByteArray(400, '\0'));
    const QJsonObject root{
        {"global", QJsonObject{
            {"core:version", "1.2.6"},
            {"core:datatype", "ci16_le"},
            {"core:sample_rate", 1000},
            {"core:offset", offset},
            {"core:author", "recorder"},
        }},
        {"captures", QJsonArray{QJsonObject{
            {"core:sample_start", offset}, {"core:frequency", 100000000},
        }}},
        {"annotations", QJsonArray{QJsonObject{
            {"core:sample_start", offset + 50}, {"core:sample_count", 5},
            {"core:label", "recorder burst"},
        }}},
    };
    const QString metaFilename = directory + "/" + name + ".sigmf-meta";
    writeBytes(metaFilename, QJsonDocument(root).toJson(QJsonDocument::Indented));
    return metaFilename;
}

QString sha512(const QByteArray &contents)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(contents, QCryptographicHash::Sha512).toHex());
}

QString writeCollection(const QString &directory, bool tupleStreams)
{
    QJsonArray streams;
    for (const QString &name : {QStringLiteral("first"), QStringLiteral("second")}) {
        const QString hash = sha512(readBytes(directory + "/" + name + ".sigmf-meta"));
        if (tupleStreams)
            streams.append(QJsonArray{name, hash});
        else
            streams.append(QJsonObject{{"name", name}, {"hash", hash}});
    }
    const QJsonObject root{{"collection", QJsonObject{
        {"core:version", "1.2.6"}, {"core:streams", streams},
    }}};
    const QString filename = directory + "/pair.sigmf-collection";
    writeBytes(filename, QJsonDocument(root).toJson(QJsonDocument::Indented));
    return filename;
}

std::vector<QJsonObject> annotationsIn(const QString &metaFilename)
{
    std::vector<QJsonObject> annotations;
    for (const auto &value : readJson(metaFilename)["annotations"].toArray())
        annotations.push_back(value.toObject());
    return annotations;
}

const Annotation *manualAnnotation(const std::vector<Annotation> &annotations)
{
    for (const auto &annotation : annotations) {
        if (annotation.manualId >= 0)
            return &annotation;
    }
    return nullptr;
}

void test_added_annotation_is_saved_into_the_recording_metadata()
{
    QTemporaryDir directory;
    const QString metaFilename = writeRecording(directory.path(), "rec");
    InputSource source;
    source.openFile(metaFilename.toUtf8().constData());

    source.addManualAnnotation(10, 20, 100000100.0, 100000200.0, "Burst", "seen twice");
    source.saveAnnotations();

    const auto annotations = annotationsIn(metaFilename);
    require(annotations.size() == 2, "the saved file does not hold both annotations");
    const QJsonObject saved = annotations[0];
    require(saved["core:sample_start"].toDouble() == 10
            && saved["core:sample_count"].toDouble() == 20
            && saved["core:freq_lower_edge"].toDouble() == 100000100.0
            && saved["core:freq_upper_edge"].toDouble() == 100000200.0
            && saved["core:label"].toString() == "Burst"
            && saved["core:comment"].toString() == "seen twice"
            && saved["core:generator"].toString() == "inspectrum-mc",
            "the drawn annotation was not saved as a SigMF annotation");
}

void test_saving_keeps_the_rest_of_the_metadata()
{
    QTemporaryDir directory;
    const QString metaFilename = writeRecording(directory.path(), "rec");
    const QJsonObject before = readJson(metaFilename);
    InputSource source;
    source.openFile(metaFilename.toUtf8().constData());

    source.addManualAnnotation(10, 20, 100000100.0, 100000200.0, "Burst", QString());
    source.saveAnnotations();

    const QJsonObject after = readJson(metaFilename);
    require(after["global"] == before["global"] && after["captures"] == before["captures"],
            "saving annotations changed the global or captures metadata");
    require(annotationsIn(metaFilename)[1] == before["annotations"].toArray()[0].toObject(),
            "saving annotations changed the recorder's own annotation");
    require(!annotationsIn(metaFilename)[0].contains("core:comment"),
            "an annotation without notes was saved with an empty comment");
}

void test_annotations_are_saved_in_sample_order()
{
    QTemporaryDir directory;
    const QString metaFilename = writeRecording(directory.path(), "rec");
    InputSource source;
    source.openFile(metaFilename.toUtf8().constData());

    source.addManualAnnotation(80, 5, 1.0, 2.0, "late", QString());
    source.addManualAnnotation(10, 5, 1.0, 2.0, "early", QString());
    source.saveAnnotations();

    const auto annotations = annotationsIn(metaFilename);
    require(annotations.size() == 3
            && annotations[0]["core:sample_start"].toDouble() == 10
            && annotations[1]["core:sample_start"].toDouble() == 50
            && annotations[2]["core:sample_start"].toDouble() == 80,
            "annotations were not saved in sample_start order");
}

void test_saved_annotation_reopens_as_an_editable_annotation()
{
    QTemporaryDir directory;
    const QString metaFilename = writeRecording(directory.path(), "rec");
    InputSource writer;
    writer.openFile(metaFilename.toUtf8().constData());
    writer.addManualAnnotation(10, 20, 100000100.0, 100000200.0, "Burst", "seen twice");
    writer.saveAnnotations();

    InputSource reader;
    reader.openFile(metaFilename.toUtf8().constData());

    const Annotation *annotation = manualAnnotation(reader.annotationList);
    require(annotation != nullptr, "the saved annotation did not reopen as editable");
    require(annotation->sampleRange.minimum == 10 && annotation->sampleRange.maximum == 30
            && annotation->frequencyRange.minimum == 100000100.0
            && annotation->frequencyRange.maximum == 100000200.0
            && annotation->label == "Burst" && annotation->comment == "seen twice"
            && annotation->event == "manual",
            "the reopened annotation lost its extent, label or notes");
    require(reader.annotationList.size() == 2 && !reader.hasUnsavedAnnotations(),
            "reopening a saved file changed its annotations");
}

void test_recorder_annotations_are_not_editable()
{
    QTemporaryDir directory;
    InputSource source;

    source.openFile(writeRecording(directory.path(), "rec").toUtf8().constData());

    require(manualAnnotation(source.annotationList) == nullptr,
            "an annotation from the recorder was marked as editable");
}

// A recording whose one annotation carries the given extension fields.
QString writeRecordingWithAnnotationFields(const QString &directory, const QJsonObject &fields)
{
    const QString metaFilename = writeRecording(directory, "coloured");
    QJsonObject root = readJson(metaFilename);
    QJsonObject annotation = root["annotations"].toArray().at(0).toObject();
    for (auto field = fields.begin(); field != fields.end(); ++field)
        annotation[field.key()] = field.value();
    root["annotations"] = QJsonArray{annotation};
    writeBytes(metaFilename, QJsonDocument(root).toJson(QJsonDocument::Indented));
    return metaFilename;
}

void test_an_annotation_colour_is_read_under_the_extension_namespace()
{
    QTemporaryDir directory;
    const QString previous = SigMFExtension::prefix();
    SigMFExtension::prefix() = QStringLiteral("gungnir");
    const QString metaFilename = writeRecordingWithAnnotationFields(
        directory.path(), {{"gungnir:color", "#00c853"}, {"other:color", "#ff0000"}});
    InputSource source;

    source.openFile(metaFilename.toUtf8().constData());

    SigMFExtension::prefix() = previous;
    require(source.annotationList.size() == 1 && source.annotationList[0].color == "#00c853",
            "the annotation's colour under the extension namespace was not read");
}

void test_packet_fields()
{
    const auto previous = SigMFExtension::prefix();
    SigMFExtension::prefix() = "gungnir";
    QTemporaryDir directory;
    const auto file = writeRecordingWithAnnotationFields(directory.path(), {
        {"gungnir:protocol", "Example"}, {"gungnir:subprotocol", "Telemetry"},
        {"gungnir:channel", 0}, {"gungnir:tx_id", "sender"}, {"gungnir:rx_id", "dest"},
        {"gungnir:advertiser_address", "peer"}, {"gungnir:access_address", "0x12345678"},
        {"other:protocol", "Ignored"}});
    InputSource source;
    source.openFile(file.toUtf8().constData());
    const auto &packet = source.annotationList.at(0);
    require(packet.protocol == "Example Telemetry" && packet.rfChannel == "Example ch 0",
            "protocol or channel was not read from the selected namespace");
    require(packet.transmitterId == "sender" && packet.receiverId == "dest"
            && packet.advertiser == "peer" && packet.accessAddress == "0x12345678",
            "packet address filters lost metadata");
    SigMFExtension::prefix() = previous;
}

void test_an_annotation_transmitter_is_read_under_the_extension_namespace()
{
    QTemporaryDir directory;
    const QString previous = SigMFExtension::prefix();
    SigMFExtension::prefix() = QStringLiteral("gungnir");
    const QString metaFilename = writeRecordingWithAnnotationFields(
        directory.path(), {{"gungnir:tx_id", "fc:3d:73:d7:9e:09"}, {"other:tx_id", "nope"}});
    InputSource source;

    source.openFile(metaFilename.toUtf8().constData());

    SigMFExtension::prefix() = previous;
    require(source.annotationList.size() == 1 && source.annotationList[0].transmitterId == "fc:3d:73:d7:9e:09",
            "the annotation's transmitter under the extension namespace was not read");
}

void test_an_absent_or_non_text_annotation_colour_is_empty()
{
    for (const QJsonObject &fields : {QJsonObject{}, QJsonObject{{"mc:color", 7}}}) {
        QTemporaryDir directory;
        InputSource source;

        source.openFile(writeRecordingWithAnnotationFields(directory.path(), fields).toUtf8().constData());

        require(source.annotationList.size() == 1 && source.annotationList[0].color.isEmpty(),
                "an annotation without a colour got one");
    }
}

void test_edited_annotation_is_saved()
{
    QTemporaryDir directory;
    const QString metaFilename = writeRecording(directory.path(), "rec");
    InputSource source;
    source.openFile(metaFilename.toUtf8().constData());
    const int id = source.addManualAnnotation(10, 20, 1.0, 2.0, "Burst", "seen twice");
    source.saveAnnotations();

    require(source.updateManualAnnotation(id, "Hopper", "three hops"),
            "the annotation could not be edited");
    require(source.hasUnsavedAnnotations(), "an edit was not marked unsaved");
    source.saveAnnotations();

    const auto annotations = annotationsIn(metaFilename);
    require(annotations.size() == 2 && annotations[0]["core:label"].toString() == "Hopper"
            && annotations[0]["core:comment"].toString() == "three hops",
            "the edited label and notes were not saved");
    require(manualAnnotation(source.annotationList)->label == "Hopper",
            "the edit did not reach the displayed annotation");
}

void test_deleted_annotation_is_removed_from_the_file()
{
    QTemporaryDir directory;
    const QString metaFilename = writeRecording(directory.path(), "rec");
    InputSource source;
    source.openFile(metaFilename.toUtf8().constData());
    const int id = source.addManualAnnotation(10, 20, 1.0, 2.0, "Burst", QString());
    source.saveAnnotations();

    require(source.removeManualAnnotation(id), "the annotation could not be deleted");
    source.saveAnnotations();

    const auto annotations = annotationsIn(metaFilename);
    require(annotations.size() == 1
            && annotations[0]["core:label"].toString() == "recorder burst",
            "deleting removed the wrong annotations from the file");
    require(source.annotationList.size() == 1, "the deleted annotation is still displayed");
}

void test_resized_annotation_is_saved()
{
    QTemporaryDir directory;
    const QString metaFilename = writeRecording(directory.path(), "rec");
    InputSource source;
    source.openFile(metaFilename.toUtf8().constData());
    const int id = source.addManualAnnotation(10, 20, 1.0, 2.0, "Burst", QString());
    source.saveAnnotations();

    require(source.setManualAnnotationExtent(id, 60, 30, 3.0, 4.0),
            "the annotation could not be resized");
    require(source.hasUnsavedAnnotations(), "a resize was not marked unsaved");
    source.saveAnnotations();

    const auto annotations = annotationsIn(metaFilename);
    require(annotations.size() == 2 && annotations[1]["core:sample_start"].toDouble() == 60
            && annotations[1]["core:sample_count"].toDouble() == 30
            && annotations[1]["core:freq_lower_edge"].toDouble() == 3.0
            && annotations[1]["core:freq_upper_edge"].toDouble() == 4.0
            && annotations[1]["core:label"].toString() == "Burst",
            "the resized extent was not saved in sample order");
    const Annotation *shown = manualAnnotation(source.annotationList);
    require(shown->sampleRange.minimum == 60 && shown->sampleRange.maximum == 90
            && shown->frequencyRange.minimum == 3.0 && shown->frequencyRange.maximum == 4.0,
            "the resize did not reach the displayed annotation");
}

void test_recorder_annotation_cannot_be_resized()
{
    QTemporaryDir directory;
    InputSource source;
    source.openFile(writeRecording(directory.path(), "rec").toUtf8().constData());

    const bool resized = source.setManualAnnotationExtent(-1, 0, 10, 1.0, 2.0);

    require(!resized && !source.hasUnsavedAnnotations()
            && source.annotationList[0].sampleRange.minimum == 50,
            "a recorder annotation was resized");
}

void test_unknown_annotation_cannot_be_edited_or_deleted()
{
    QTemporaryDir directory;
    InputSource source;
    source.openFile(writeRecording(directory.path(), "rec").toUtf8().constData());

    const bool edited = source.updateManualAnnotation(7, "x", QString());
    const bool deleted = source.removeManualAnnotation(7);

    require(!edited && !deleted && !source.hasUnsavedAnnotations(),
            "an unknown annotation id changed the recording");
}

void test_changes_are_unsaved_until_saved()
{
    QTemporaryDir directory;
    InputSource source;
    source.openFile(writeRecording(directory.path(), "rec").toUtf8().constData());
    require(!source.hasUnsavedAnnotations(), "a freshly opened recording reads as unsaved");

    source.addManualAnnotation(10, 20, 1.0, 2.0, "Burst", QString());
    require(source.hasUnsavedAnnotations(), "a new annotation was not marked unsaved");
    source.saveAnnotations();

    require(!source.hasUnsavedAnnotations(), "saving did not clear the unsaved state");
}

void test_first_save_keeps_a_backup_of_the_original()
{
    QTemporaryDir directory;
    const QString metaFilename = writeRecording(directory.path(), "rec");
    const QByteArray original = readBytes(metaFilename);
    InputSource source;
    source.openFile(metaFilename.toUtf8().constData());

    source.addManualAnnotation(10, 20, 1.0, 2.0, "first", QString());
    source.saveAnnotations();
    source.addManualAnnotation(30, 20, 1.0, 2.0, "second", QString());
    source.saveAnnotations();

    require(readBytes(metaFilename + ".bak") == original,
            "the backup does not hold the metadata as it was before the first save");
}

void test_annotation_in_a_recording_with_an_offset_uses_its_sample_start()
{
    QTemporaryDir directory;
    const QString metaFilename = writeRecording(directory.path(), "rec", 32);
    InputSource source;
    source.openFile(metaFilename.toUtf8().constData());

    source.addManualAnnotation(2, 4, 1.0, 2.0, "Burst", QString());
    source.saveAnnotations();

    require(annotationsIn(metaFilename)[0]["core:sample_start"].toDouble() == 34,
            "the annotation's sample_start ignored core:offset");
    InputSource reader;
    reader.openFile(metaFilename.toUtf8().constData());
    require(manualAnnotation(reader.annotationList)->sampleRange.minimum == 2,
            "the reopened annotation moved within the recording");
}

void test_aligned_channel_shows_a_new_annotation_on_the_collection_timeline()
{
    QTemporaryDir directory;
    auto source = std::make_shared<InputSource>();
    source->openFile(writeRecording(directory.path(), "rec", 32).toUtf8().constData());
    AlignedSampleSource aligned(source, 32, 200);

    source->addManualAnnotation(2, 4, 1.0, 2.0, "Burst", QString());
    aligned.refreshAnnotations();

    const Annotation *annotation = manualAnnotation(aligned.annotationList);
    require(annotation != nullptr && annotation->sampleRange.minimum == 34
            && aligned.annotationList.size() == 2,
            "the aligned channel did not show the new annotation at its timeline position");
}

void test_saving_a_collection_recording_updates_the_collection_hash(bool tupleStreams)
{
    QTemporaryDir directory;
    writeRecording(directory.path(), "first", 0);
    writeRecording(directory.path(), "second", 32);
    const QString collectionFilename = writeCollection(directory.path(), tupleStreams);
    const auto collection = SigMFCollection::open(collectionFilename);

    collection.recordings[1].source->addManualAnnotation(2, 4, 1.0, 2.0, "Burst", QString());
    collection.recordings[1].source->saveAnnotations();

    const auto reopened = SigMFCollection::open(collectionFilename);
    require(manualAnnotation(reopened.recordings[1].alignedSource->annotationList) != nullptr,
            "the reopened collection does not show the saved annotation");
    require(readBytes(collectionFilename + ".bak").size() > 0,
            "the collection was rewritten without a backup");
}

void test_raw_recording_cannot_save_annotations()
{
    QTemporaryDir directory;
    const QString rawFilename = directory.path() + "/rec.cfile";
    writeBytes(rawFilename, QByteArray(800, '\0'));
    InputSource source;

    source.openFile(rawFilename.toUtf8().constData());

    require(!source.canSaveAnnotations(),
            "a recording without SigMF metadata claims it can save annotations");
}

}

int main()
{
    try {
        test_added_annotation_is_saved_into_the_recording_metadata();
        test_saving_keeps_the_rest_of_the_metadata();
        test_annotations_are_saved_in_sample_order();
        test_saved_annotation_reopens_as_an_editable_annotation();
        test_recorder_annotations_are_not_editable();
        test_packet_fields();
        test_an_annotation_colour_is_read_under_the_extension_namespace();
        test_an_annotation_transmitter_is_read_under_the_extension_namespace();
        test_an_absent_or_non_text_annotation_colour_is_empty();
        test_edited_annotation_is_saved();
        test_deleted_annotation_is_removed_from_the_file();
        test_resized_annotation_is_saved();
        test_recorder_annotation_cannot_be_resized();
        test_unknown_annotation_cannot_be_edited_or_deleted();
        test_changes_are_unsaved_until_saved();
        test_first_save_keeps_a_backup_of_the_original();
        test_annotation_in_a_recording_with_an_offset_uses_its_sample_start();
        test_aligned_channel_shows_a_new_annotation_on_the_collection_timeline();
        test_saving_a_collection_recording_updates_the_collection_hash(false);
        test_saving_a_collection_recording_updates_the_collection_hash(true);
        test_raw_recording_cannot_save_annotations();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
