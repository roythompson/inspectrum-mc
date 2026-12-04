/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "sigmfcollection.h"
#include "collectionchannellayout.h"
#include "spectrogramdecimation.h"
#include "timelinemagnitude.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

static QByteArray writeRecording(const QString &directory, const QString &name,
                                 int offset, const QString &role, int streamId)
{
    QFile data(directory + "/" + name + ".sigmf-data");
    if (!data.open(QFile::WriteOnly))
        throw std::runtime_error("unable to create test Dataset");
    const qint16 samples[] = {1000, -1000, 2000, -2000};
    data.write(reinterpret_cast<const char *>(samples), sizeof(samples));
    data.close();

    QJsonObject global{
        {"core:version", "1.2.6"},
        {"core:datatype", "ci16_le"},
        {"core:sample_rate", 1024},
        {"core:offset", offset},
        {"mc:antenna_role", role},
        {"mc:antenna_role_label", role == "channel_c" ? "Channel C" : "Channel B"},
        {"mc:stream_id_hex", QString("0x%1").arg(streamId, 8, 16, QLatin1Char('0')).toUpper()},
        {"mc:adrv", 1},
        {"mc:lane", role == "channel_c" ? 1 : 2},
    };
    QJsonObject firstCapture{
        {"core:sample_start", offset}, {"core:frequency", 100000000},
    };
    QJsonObject secondCapture{
        {"core:sample_start", offset + 1}, {"core:frequency", 101000000},
    };
    if (role == "channel_c") {
        firstCapture["core:datetime"] = "2000-01-01T00:00:02Z";
        secondCapture["core:datetime"] = "2000-01-01T00:00:02.0009765625Z";
    }
    QJsonArray captures{firstCapture, secondCapture};
    QJsonArray annotations{
        QJsonObject{
            {"core:sample_start", offset + 1}, {"core:sample_count", 1},
            {"core:label", "mc:calibration"}, {"mc:event", "calibration"},
        },
        QJsonObject{
            {"core:sample_start", offset + 1}, {"core:sample_count", 1},
            {"core:label", "mc:data_invalid"}, {"mc:event", "data_invalid"},
        },
        QJsonObject{
            {"core:sample_start", offset + 1}, {"core:sample_count", 1},
            {"core:label", "context: sample_rate=1024Hz frequency=101000000Hz"},
        },
        QJsonObject{
            {"core:sample_start", offset}, {"core:sample_count", 2},
            {"core:label", "mc:tune_transition"},
            {"mc:event", "tune_transition"},
        },
        QJsonObject{
            {"core:sample_start", offset + 1}, {"core:sample_count", 1},
            {"core:label", "state_event_indicators"},
            {"mc:event", "state_event"},
            {"mc:vrt_state_event_indicators", QJsonObject{
                {"valid_data_enable", 1}, {"valid_data_indicator", 0},
                {"user_defined", 0},
            }},
        },
        QJsonObject{
            {"core:sample_start", offset + 1}, {"core:sample_count", 1},
            {"core:label", "state_event_indicators"},
            {"mc:event", "state_event"},
            {"mc:vrt_state_event_indicators", QJsonObject{
                {"valid_data_enable", 1}, {"valid_data_indicator", 0},
                {"user_defined", 1},
            }},
        },
        QJsonObject{
            {"core:sample_start", offset + 1}, {"core:sample_count", 1},
            {"core:label", "state_event_indicators"},
            {"mc:event", "state_event"},
            {"mc:vrt_state_event_indicators", QJsonObject{
                {"valid_data_enable", 0}, {"valid_data_indicator", 0},
                {"user_defined", 0x94},
            }},
        },
        QJsonObject{
            {"core:sample_start", offset + 1}, {"core:sample_count", 1},
            {"core:label", "state_event_indicators"},
            {"mc:event", "state_event"},
            {"mc:vrt_state_event_indicators", QJsonObject{
                {"valid_data_enable", 1}, {"valid_data_indicator", 1},
                {"user_defined", 0},
            }},
        },
        QJsonObject{
            {"core:sample_start", offset + 1}, {"core:sample_count", 1},
            {"core:label", "PPS"},
            {"mc:event", "pps"},
            {"mc:datetime", "2000-01-01T00:00:03Z"},
            {"mc:gps_status", QJsonObject{
                {"state_name", "holdover"}, {"geolocation_valid", true},
            }},
            {"mc:gps", QJsonObject{
                {"fix_datetime", "2000-01-01T00:00:03Z"},
                {"latitude_degrees", 12.3456789},
                {"longitude_degrees", -98.7654321},
                {"altitude_meters", 279.9},
            }},
        },
        QJsonObject{
            {"core:sample_start", offset + 1}, {"core:sample_count", 1},
            {"mc:event", "gps"},
            {"mc:datetime", "2000-01-01T00:00:03.125Z"},
            {"mc:gps_status", QJsonObject{
                {"state_name", "locked"}, {"geolocation_valid", true},
            }},
            {"mc:gps", QJsonObject{
                {"fix_datetime", "2000-01-01T00:00:03.125Z"},
                {"latitude_degrees", 12.3456789},
                {"longitude_degrees", -98.7654321},
                {"speed_over_ground_meters_per_second", 4.5},
                {"track_degrees", 91.25},
            }},
        },
        QJsonObject{
            {"core:sample_start", offset + 1}, {"core:sample_count", 1},
            {"core:label", "INS"},
            {"core:comment", "yaw=12.00 pitch=3.00 roll=-4.00 deg"},
            {"mc:event", "navigation"},
            {"mc:datetime", "2000-01-01T00:00:02.000000000000000001Z"},
            {"mc:packet_datetime", "2000-01-01T00:00:02.0009765625Z"},
            {"mc:ins", QJsonObject{
                {"fix_datetime", "2000-01-01T00:00:02.000000000000000001Z"},
                {"latitude_degrees", 23.4567891},
                {"longitude_degrees", -87.6543219},
                {"altitude_meters", 336.15625},
                {"speed_over_ground_meters_per_second", 5.25},
                {"heading_degrees", 123.5},
                {"track_degrees", 124.25},
            }},
        },
    };
    if (role != "channel_c") {
        annotations.append(QJsonObject{
            {"core:sample_start", offset + 1}, {"core:sample_count", 1},
            {"core:label", "INS"},
            {"mc:event", "navigation"},
            {"mc:datetime", "2000-01-01T00:00:02.98046875Z"},
            {"mc:packet_datetime", "2000-01-01T00:00:03Z"},
            {"mc:ins", QJsonObject{
                {"fix_datetime", "2000-01-01T00:00:02.98046875Z"},
            }},
        });
    }
    const auto metadata = QJsonDocument(QJsonObject{
        {"global", global}, {"captures", captures}, {"annotations", annotations},
    }).toJson(QJsonDocument::Indented);
    QFile meta(directory + "/" + name + ".sigmf-meta");
    if (!meta.open(QFile::WriteOnly) || meta.write(metadata) != metadata.size())
        throw std::runtime_error("unable to create test Metadata");
    return metadata;
}

static void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

int main(int argc, char **argv)
{
    try {
        CollectionChannelLayout layout;
        layout.reset(3);
        require(layout.visibleCount() == 3 && layout.rowCount() == 3,
                "stacked collection layout did not initialize correctly");
        require(layout.setVisible(1, false) && layout.rowFor(2) == 1,
                "hidden collection channel did not collapse the stacked layout");
        layout.setMode(CollectionChannelLayout::Mode::Overlay);
        require(layout.rowCount() == 1 && layout.rowFor(0) == 0 && layout.rowFor(2) == 0,
                "visible collection channels did not share the overlay row");
        require(layout.rowFor(1) == -1 && !layout.setVisible(3, false),
                "collection visibility bounds were not enforced");

        CollectionChannelLayout ordered;
        ordered.reset(3);
        require(ordered.moveChannelBefore(2, 0)
                    && ordered.displayOrder() == std::vector<std::size_t>({2, 0, 1}),
                "dragging the last channel to the top did not reorder it");
        require(ordered.rowFor(2) == 0 && ordered.rowFor(0) == 1 && ordered.rowFor(1) == 2,
                "stacked rows did not follow the display order");
        require(ordered.moveChannelBefore(2, ordered.channelCount())
                    && ordered.displayOrder() == std::vector<std::size_t>({0, 1, 2}),
                "dropping a channel past the last row did not move it to the bottom");
        ordered.setVisible(1, false);
        require(ordered.moveChannelBefore(2, 0) && ordered.rowFor(2) == 0
                    && ordered.rowFor(0) == 1 && ordered.rowFor(1) == -1,
                "hidden channels were counted as stacked rows after reordering");
        require(!ordered.moveChannelBefore(3, 0) && !ordered.moveChannelBefore(0, 4),
                "channel reordering bounds were not enforced");
        require(!ordered.setDisplayOrder({0, 0, 1}) && !ordered.setDisplayOrder({0, 1})
                    && ordered.setDisplayOrder({1, 2, 0})
                    && ordered.displayOrder() == std::vector<std::size_t>({1, 2, 0}),
                "display order accepted a list that is not a permutation of the channels");
        ordered.reset(3);
        require(ordered.displayOrder() == std::vector<std::size_t>({0, 1, 2}),
                "reset did not restore the file order");

        const float fineSpectrogram[] = {
            -80.0f, -20.0f, -60.0f,
            -30.0f, -40.0f, -70.0f,
            -50.0f, -10.0f, -90.0f,
            -60.0f, -50.0f, -15.0f,
        };
        float decimatedSpectrogram[6] = {};
        SpectrogramDecimation::maxHoldPairs(decimatedSpectrogram, fineSpectrogram, 2, 3);
        require(decimatedSpectrogram[0] == -30.0f
                && decimatedSpectrogram[1] == -20.0f
                && decimatedSpectrogram[2] == -60.0f
                && decimatedSpectrogram[3] == -50.0f
                && decimatedSpectrogram[4] == -10.0f
                && decimatedSpectrogram[5] == -15.0f,
                "spectrogram time decimation did not preserve per-bin maxima");
        require(SpectrogramDecimation::closestZoomExponent(1024, 1000, 8000) == 7
                && SpectrogramDecimation::closestZoomExponent(1024, 1000, 10000000) == -3,
                "timeline range did not choose the closest supported time zoom");
        require(SpectrogramDecimation::minimumZoomExponentForFit(
                    1024, 1000, 10000000) == -4
                && SpectrogramDecimation::minimumZoomExponentForFit(
                    1024, 1000, 1000000) == 0
                && SpectrogramDecimation::fitTimeDecimation(
                    1024, 1000, 10000000) == 10
                && SpectrogramDecimation::fitTimeDecimation(
                    1024, 1000, 307200000) == 300
                && SpectrogramDecimation::timeDecimationForExponent(-12) == 4096,
                "fit-to-file time zoom did not select the required max-hold level");

        if (argc == 2) {
            auto collection = SigMFCollection::open(QString::fromLocal8Bit(argv[1]));
            std::cout << collection.recordings.size() << " recordings, "
                      << collection.timelineLength << " samples" << std::endl;
            for (const auto &recording : collection.recordings)
                std::cout << recording.collectionOffset << " "
                          << recording.label.toStdString() << std::endl;
            return 0;
        }
        QTemporaryDir temporary;
        require(temporary.isValid(), "unable to create temporary directory");
        const auto omniMeta = writeRecording(temporary.path(), "channel_c", 0, "channel_c", 0x100);
        const auto nsMeta = writeRecording(temporary.path(), "channel-b", 32, "channel_b", 0x101);
        QJsonArray streams{
            QJsonObject{{"name", "channel_c"},
                {"hash", QString::fromLatin1(QCryptographicHash::hash(omniMeta, QCryptographicHash::Sha512).toHex())},
                {"mc:offset", 0}},
            QJsonObject{{"name", "channel-b"},
                {"hash", QString::fromLatin1(QCryptographicHash::hash(nsMeta, QCryptographicHash::Sha512).toHex())},
                {"mc:offset", 32}},
        };
        const auto collectionBytes = QJsonDocument(QJsonObject{{"collection", QJsonObject{
            {"core:version", "1.2.6"}, {"mc:timeline_length", 40}, {"core:streams", streams},
        }}}).toJson(QJsonDocument::Indented);
        const QString collectionPath = temporary.path() + "/test.sigmf-collection";
        QFile collectionFile(collectionPath);
        require(collectionFile.open(QFile::WriteOnly), "unable to create Collection");
        collectionFile.write(collectionBytes);
        collectionFile.close();

        auto collection = SigMFCollection::open(collectionPath);
        require(collection.recordings.size() == 2, "wrong recording count");
        require(collection.timelineLength == 40, "wrong timeline length");
        require(collection.recordings[1].collectionOffset == 32, "wrong collection offset");
        require(collection.recordings[1].label.contains("Channel B | Stream 0X00000101 | ADRV1 lane 2"),
                "channel label does not contain resolved mapping");
        const QJsonObject channelBMetadata = collection.recordings[1].source->metadata();
        require(channelBMetadata.value("global").toObject().value("mc:antenna_role").toString()
                        == "channel_b"
                    && channelBMetadata.value("captures").toArray().size() == 2,
                "recording metadata was not kept for display");
        require(collection.recordings[1].alignedSource->getSamples(0, 1) == nullptr,
                "samples before channel start must be absent");
        auto sample = collection.recordings[1].alignedSource->getSamples(32, 1);
        require(sample != nullptr && std::abs(sample[0].real() - 1000.0f / 32768.0f) < 1e-6f,
                "aligned sample mapping is incorrect");
        require(collection.recordings[1].alignedSource->annotationList[0].sampleRange.minimum == 33,
                "annotation was not translated to the collection timeline");
        require(collection.recordings[1].alignedSource->centerFrequencyAt(32) == 100000000
                && collection.recordings[1].alignedSource->centerFrequencyAt(33) == 101000000,
                "capture frequency changes were not aligned to the collection timeline");
        require(collection.recordings[0].alignedSource->hasFrequencyInformation()
                && collection.recordings[1].alignedSource->hasFrequencyInformation(),
                "SigMF capture frequency availability was not propagated");
        double minimumCenterFrequency = 0.0;
        double maximumCenterFrequency = 0.0;
        require(collection.recordings[0].alignedSource->centerFrequencyRange(
                    minimumCenterFrequency, maximumCenterFrequency)
                && minimumCenterFrequency == 100000000
                && maximumCenterFrequency == 101000000,
                "SigMF hopping frequency extent was not propagated");
        require(collection.recordings[0].source->utcTimeAt(0)
                    == "2000-01-01T00:00:02Z"
                && collection.recordings[0].source->utcTimeAt(1)
                    == "2000-01-01T00:00:02.0009765625Z",
                "UTC hover time was not calculated from SigMF capture anchors");
        require(collection.recordings[1].alignedSource->utcTimeAt(31).isEmpty()
                && collection.recordings[1].alignedSource->utcTimeAt(32)
                    == "2000-01-01T00:00:02.9990234375Z"
                && collection.recordings[1].alignedSource->utcTimeAt(33)
                    == "2000-01-01T00:00:03Z",
                "annotation-derived UTC hover time was not aligned to the collection timeline");
        require(collection.recordings[0].source->annotationList.size() == 7
                && collection.recordings[0].source->annotationList[2].event == "context"
                && collection.recordings[0].source->annotationList[2].label
                    == "Frequency: 101 MHz"
                && collection.recordings[0].source->annotationList[2].utcTime
                    == "2000-01-01T00:00:02.0009765625Z",
                "legacy context annotation label was not inferred as an event");
        require(std::none_of(
                    collection.recordings[0].source->annotationList.begin(),
                    collection.recordings[0].source->annotationList.end(),
                    [](const Annotation &annotation) {
                        return annotation.event == "tune_transition";
                    }),
                "derived tune interval was shown instead of its context marker");
        require(collection.recordings[0].source->annotationList[0].event
                    == "calibration"
                && collection.recordings[0].source->annotationList[1].event
                    == "data_invalid"
                && collection.recordings[0].source->annotationList[3].label
                    == "Valid data enabled"
                && std::none_of(
                    collection.recordings[0].source->annotationList.begin(),
                    collection.recordings[0].source->annotationList.end(),
                    [](const Annotation &annotation) {
                        return annotation.label == "Valid data disabled"
                            || annotation.label == "Calibration started"
                            || annotation.label == "State/event update";
                    }),
                "derived intervals did not replace redundant raw state events");
        require(collection.recordings[0].source->annotationList[4].event == "pps"
                && collection.recordings[0].source->annotationList[4].utcTime
                    == "2000-01-01T00:00:03Z"
                && collection.recordings[0].source->annotationList[4].comment
                    .contains("GPS holdover")
                && collection.recordings[0].source->annotationList[4].comment
                    .contains("lat=12.3456789 lon=-98.7654321"),
                "PPS GPS payload was not decoded");
        require(collection.recordings[0].source->annotationList[5].event == "gps"
                && collection.recordings[0].source->annotationList[5].label
                    == "GPS update"
                && collection.recordings[0].source->annotationList[5].comment
                    .contains("GPS locked")
                && collection.recordings[0].source->annotationList[5].comment
                    .contains("speed=4.50 m/s")
                && collection.recordings[0].source->annotationList[5].comment
                    .contains("track=91.25 deg"),
                "formatted GPS update payload was not decoded");
        require(collection.recordings[0].source->annotationList[6].event
                    == "navigation"
                && collection.recordings[0].source->annotationList[6]
                       .sampleRange.minimum == 0
                && collection.recordings[0].source->annotationList[6]
                       .packetSample == 1
                && collection.recordings[0].source->annotationList[6].utcTime
                    == "2000-01-01T00:00:02.000000000000000001Z"
                && collection.recordings[0].source->annotationList[6]
                       .packetUtcTime
                    == "2000-01-01T00:00:02.0009765625Z"
                && collection.recordings[0].source->annotationList[6].comment
                    .contains("yaw=12.00 pitch=3.00 roll=-4.00 deg")
                && collection.recordings[0].source->annotationList[6].comment
                    .contains("lat=23.4567891 lon=-87.6543219")
                && collection.recordings[0].source->annotationList[6].comment
                    .contains("alt=336.16 m")
                && collection.recordings[0].source->annotationList[6].comment
                    .contains("speed=5.25 m/s")
                && collection.recordings[0].source->annotationList[6].comment
                    .contains("heading=123.50 deg")
                && collection.recordings[0].source->annotationList[6].comment
                    .contains("track=124.25 deg"),
                "formatted INS navigation position was not decoded");
        require(std::none_of(
                    collection.recordings[1].source->annotationList.begin(),
                    collection.recordings[1].source->annotationList.end(),
                    [](const Annotation &annotation) {
                        return annotation.event == "navigation";
                    }),
                "out-of-recording INS measurement was shown at packet arrival time");
        const auto preRecordingINS = std::find_if(
            collection.recordings[1].alignedSource->annotationList.begin(),
            collection.recordings[1].alignedSource->annotationList.end(),
            [](const Annotation &annotation) {
                return annotation.event == "navigation";
            });
        require(preRecordingINS
                    != collection.recordings[1].alignedSource->annotationList.end()
                && preRecordingINS->sampleRange.minimum == 13
                && preRecordingINS->packetSample == 33,
                "pre-recording INS measurement was not preserved on the collection timeline");
        const auto magnitude = TimelineMagnitude::summarize(
            collection.recordings[1].alignedSource, 40, 40, 8);
        require(magnitude.size() == 40 && !std::isfinite(magnitude[31])
                && std::isfinite(magnitude[32]) && std::isfinite(magnitude[33]),
                "timeline magnitude did not preserve the aligned channel extent");

        QFile corrupt(temporary.path() + "/channel-b.sigmf-meta");
        require(corrupt.open(QFile::Append), "unable to corrupt test Metadata");
        corrupt.write(" ");
        corrupt.close();
        bool rejected = false;
        try {
            SigMFCollection::open(collectionPath);
        } catch (const std::exception &error) {
            rejected = std::string(error.what()).find("SHA-512 mismatch") != std::string::npos;
        }
        require(rejected, "metadata hash mismatch was not rejected clearly");

        // Keep the first channel as ci16_le and vary the second channel's
        // on-disk representation. Verify decoded values and sample alignment,
        // not just successful metadata loading.
        auto writeVariant = [&](const QString &datatype, const QByteArray &data,
                                int sampleRate = 1024) {
            auto metadata = QJsonDocument::fromJson(nsMeta).object();
            auto global = metadata["global"].toObject();
            global["core:datatype"] = datatype;
            global["core:sample_rate"] = sampleRate;
            metadata["global"] = global;
            const auto bytes = QJsonDocument(metadata).toJson(QJsonDocument::Indented);
            require(corrupt.open(QFile::WriteOnly | QFile::Truncate),
                    "unable to write variant Metadata");
            require(corrupt.write(bytes) == bytes.size(), "unable to write Metadata bytes");
            corrupt.close();
            QFile dataset(temporary.path() + "/channel-b.sigmf-data");
            require(dataset.open(QFile::WriteOnly | QFile::Truncate),
                    "unable to write variant Dataset");
            require(dataset.write(data) == data.size(), "unable to write Dataset bytes");
            dataset.close();
            auto stream = streams[1].toObject();
            stream["hash"] = QString::fromLatin1(
                QCryptographicHash::hash(bytes, QCryptographicHash::Sha512).toHex());
            streams[1] = stream;
            const auto collectionBytes = QJsonDocument(QJsonObject{{"collection", QJsonObject{
                {"core:version", "1.2.6"}, {"mc:timeline_length", 40}, {"core:streams", streams},
            }}}).toJson(QJsonDocument::Indented);
            require(collectionFile.open(QFile::WriteOnly | QFile::Truncate),
                    "unable to write variant Collection");
            require(collectionFile.write(collectionBytes) == collectionBytes.size(),
                    "unable to write Collection bytes");
            collectionFile.close();
        };
        struct DatatypeCase {
            const char *datatype;
            const char *hex;
            float real;
            float imaginary;
        };
        const float unsignedValue = (192.0f - 127.4f) / 128.0f;
        const float unsignedImaginary = (64.0f - 127.4f) / 128.0f;
        const DatatypeCase cases[] = {
            {"cf32_le", "0000003f000000bf", 0.5f, -0.5f},
            {"ci32_le", "00000040000000c0", 0.5f, -0.5f},
            {"ci16_le", "004000c0", 0.5f, -0.5f},
            {"ci8", "40c0", 0.5f, -0.5f},
            {"cu8", "c040", unsignedValue, unsignedImaginary},
            {"rf32_le", "0000003f", 0.5f, 0.0f},
            {"ri16_le", "0040", 0.5f, 0.0f},
            {"ri8", "40", 0.5f, 0.0f},
            {"ru8", "c0", unsignedValue, 0.0f},
        };
        for (const auto &test : cases) {
            const auto sample = QByteArray::fromHex(test.hex);
            writeVariant(test.datatype, sample + sample);
            const auto variant = SigMFCollection::open(collectionPath);
            require(variant.recordings.size() == 2 && variant.sampleRate == 1024
                    && variant.timelineLength == 40,
                    "mixed datatype Collection lost its channels or timeline");
            const auto &channel = variant.recordings[1];
            require(channel.source->count() == 2 && channel.collectionOffset == 32,
                    "datatype sample size changed the recording extent");
            const auto decoded = channel.alignedSource->getSamples(32, 2);
            require(decoded && std::abs(decoded[0] - std::complex<float>(test.real, test.imaginary)) < 1e-6f
                    && std::abs(decoded[1] - decoded[0]) < 1e-6f,
                    "Collection datatype was not decoded correctly");
            require(!channel.alignedSource->getSamples(31, 1)
                    && !channel.alignedSource->getSamples(34, 1),
                    "mixed datatype Collection did not preserve blank timeline regions");
        }

        writeVariant("cf32_le", QByteArray::fromHex("0000003f000000bf"), 2048);
        rejected = false;
        try {
            SigMFCollection::open(collectionPath);
        } catch (const std::exception &error) {
            rejected = std::string(error.what()).find("equal sample rates") != std::string::npos;
        }
        require(rejected, "mixed Collection sample rates were not rejected clearly");

        writeVariant("cf64_le", QByteArray(32, '\0'));
        rejected = false;
        try {
            SigMFCollection::open(collectionPath);
        } catch (const std::exception &error) {
            rejected = std::string(error.what()).find("unsupported datatype") != std::string::npos;
        }
        require(rejected, "unsupported Collection datatype was not rejected clearly");
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
