/*
 *  Copyright (C) 2015, Mike Walters <mike@flomp.net>
 *  Copyright (C) 2015, Jared Boone <jared@sharebrained.com>
 *  Copyright (C) 2026, Roy Thompson
 *
 *  This file is part of inspectrum.
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "inputsource.h"
#include "sigmfextension.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <stdexcept>
#include <algorithm>
#include <cmath>
#include <limits>

#include <QFileInfo>
#include <QDateTime>

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringList>

static const QString manualAnnotationGenerator = QStringLiteral("inspectrum-mc");

// Use structured fields so edits to display labels do not change packet filters.
static void readPacketFields(const QJsonObject &object, Annotation &annotation)
{
    const QString radio = object[SigMFExtension::key("protocol")].toString().trimmed();
    const QString subtype = object[SigMFExtension::key("subprotocol")].toString().trimmed();
    annotation.protocol = radio;
    if (!radio.isEmpty() && !subtype.isEmpty())
        annotation.protocol += QLatin1Char(' ') + subtype;
    const auto channel = object[SigMFExtension::key("channel")];
    const QString number = channel.isDouble() ? QString::number(channel.toDouble(), 'g', 15)
                                               : channel.toString().trimmed();
    if (!radio.isEmpty() && !number.isEmpty())
        annotation.rfChannel = radio + QStringLiteral(" ch ") + number;
    annotation.transmitterId = object[SigMFExtension::key("tx_id")].toString();
    annotation.receiverId = object[SigMFExtension::key("rx_id")].toString();
    annotation.advertiser = object[SigMFExtension::key("advertiser_address")].toString();
    annotation.accessAddress = object[SigMFExtension::key("access_address")].toString();
}

static bool isManualAnnotation(const QJsonObject &annotation)
{
    return annotation["core:generator"].toString() == manualAnnotationGenerator;
}

static quint64 jsonUInt(const QJsonObject &object, const QString &key,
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
        const auto result = value.toString().toULongLong(&ok);
        if (ok)
            return result;
    } else if (value.isDouble()) {
        const double number = value.toDouble();
        // Collection-local coordinates are deliberately small enough to be
        // represented exactly by Qt 5's JSON number implementation.
        if (std::isfinite(number) && number >= 0 && std::floor(number) == number
            && number <= 9007199254740991.0)
            return static_cast<quint64>(number);
    }
    throw std::runtime_error(QString("Field %1 is not an exact non-negative integer").arg(key).toStdString());
}

static bool parseUtcTimestamp(const QString &text, qint64 &unixSeconds,
                              qint64 &fractionalPicoseconds)
{
    static const QRegularExpression expression(
        QStringLiteral(
            R"(^(\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2})(?:\.(\d+))?(Z|[+-]\d{2}:\d{2})$)"));
    const auto match = expression.match(text);
    if (!match.hasMatch())
        return false;

    const QDateTime dateTime = QDateTime::fromString(
        match.captured(1) + match.captured(3), Qt::ISODate);
    if (!dateTime.isValid())
        return false;

    // SigMF producers may retain sub-picosecond source precision. Internally
    // we use picoseconds, so accept the full fraction and truncate only the
    // digits beyond that representation instead of rejecting the timestamp.
    QString fraction = match.captured(2).left(12);
    fraction = fraction.leftJustified(12, QLatin1Char('0'));
    bool fractionOk = true;
    fractionalPicoseconds = fraction.isEmpty() ? 0 : fraction.toLongLong(&fractionOk);
    if (!fractionOk)
        return false;
    unixSeconds = dateTime.toSecsSinceEpoch();
    return true;
}

static QString annotationEvent(const QJsonObject &annotation,
                               const QString &label)
{
    const QString explicitEvent = annotation[SigMFExtension::key("event")].toString();
    if (!explicitEvent.isEmpty())
        return explicitEvent;
    // Older recordings omit the event key but use these stable labels.
    // Recover those event types so timelines do not collapse context changes
    // into tiny duration rectangles at overview zoom levels.
    if (label.startsWith("context:", Qt::CaseInsensitive))
        return QStringLiteral("context");
    if (label == QStringLiteral("gap"))
        return QStringLiteral("gap");
    if (label == QStringLiteral("state_event_indicators"))
        return QStringLiteral("state_event");
    if (label == QStringLiteral("GPS update"))
        return QStringLiteral("gps");
    const QString extensionLabelPrefix = SigMFExtension::key(QString());
    if (label.startsWith(extensionLabelPrefix))
        return label.mid(extensionLabelPrefix.size());
    if (label == QStringLiteral("dropped_fully_overlapped_packet")
        || label == QStringLiteral("trimmed_overlapping_samples"))
        return QStringLiteral("overlap");
    return {};
}

static QString conciseFrequency(double frequencyHz)
{
    const double magnitude = std::abs(frequencyHz);
    double scale = 1.0;
    QString suffix = QStringLiteral(" Hz");
    if (magnitude >= 1.0e9) {
        scale = 1.0e9;
        suffix = QStringLiteral(" GHz");
    } else if (magnitude >= 1.0e6) {
        scale = 1.0e6;
        suffix = QStringLiteral(" MHz");
    } else if (magnitude >= 1.0e3) {
        scale = 1.0e3;
        suffix = QStringLiteral(" kHz");
    }
    QString value = QString::number(
        frequencyHz / scale, 'f', scale == 1.0 ? 0 : 3);
    if (value.contains(QLatin1Char('.'))) {
        value.remove(QRegularExpression("0+$"));
        value.remove(QRegularExpression("\\.$"));
    }
    return value + suffix;
}

static QString stateEventDescription(const QJsonObject &annotation,
                                     bool &calibrationActive)
{
    const QJsonObject indicators =
        annotation[SigMFExtension::key("vrt_state_event_indicators")].toObject();
    if (indicators.isEmpty())
        return QStringLiteral("State/event update");
    const bool validEnabled = indicators["valid_data_enable"].toInt() != 0;
    const bool valid = indicators["valid_data_indicator"].toInt() != 0;
    const bool calibration = (indicators["user_defined"].toInt() & 0x01) != 0;
    if (!validEnabled)
        return QStringLiteral("State/event update");

    QString description;
    if (valid)
        description = QStringLiteral("Valid data enabled");
    else if (calibration && !calibrationActive)
        description = QStringLiteral("Calibration started");
    else if (!calibration && calibrationActive)
        description = QStringLiteral("Calibration ended; data still invalid");
    else if (!valid)
        description = QStringLiteral("Valid data disabled");
    else
        description = QStringLiteral("State/event update");
    calibrationActive = calibration;
    return description;
}

static QString gpsPayloadDescription(const QJsonObject &annotation)
{
    const QJsonObject gps = annotation[SigMFExtension::key("gps")].toObject();
    if (gps.isEmpty())
        return {};

    const QJsonObject status = annotation[SigMFExtension::key("gps_status")].toObject();
    QString state = status["state_name"].toString();
    if (state.isEmpty()) {
        const QJsonObject indicators = annotation[
            SigMFExtension::key("vrt_state_event_indicators")].toObject();
        const int rawState = indicators["user_defined"].toInt() & 0x0f;
        static const QStringList names{
            QStringLiteral("unknown"), QStringLiteral("no fix"),
            QStringLiteral("acquiring"), QStringLiteral("locked"),
            QStringLiteral("holdover"), QStringLiteral("stale"),
            QStringLiteral("alarm"),
        };
        state = rawState < names.size() ? names[rawState]
                                        : QStringLiteral("reserved");
    } else {
        state.replace(QLatin1Char('_'), QLatin1Char(' '));
    }

    QStringList parts{QStringLiteral("GPS %1").arg(state)};
    const QString fix = gps["fix_datetime"].toString();
    if (!fix.isEmpty())
        parts.append(QStringLiteral("fix %1").arg(fix));

    const QJsonValue latitude = gps["latitude_degrees"];
    const QJsonValue longitude = gps["longitude_degrees"];
    if (latitude.isDouble() && longitude.isDouble()) {
        parts.append(QStringLiteral("lat=%1 lon=%2")
                         .arg(latitude.toDouble(), 0, 'f', 7)
                         .arg(longitude.toDouble(), 0, 'f', 7));
    } else if (!status["geolocation_valid"].toBool()) {
        parts.append(QStringLiteral("position unavailable"));
    }

    const QJsonValue altitude = gps["altitude_meters"];
    if (altitude.isDouble())
        parts.append(QStringLiteral("alt=%1 m").arg(altitude.toDouble(), 0, 'f', 2));
    const QJsonValue speed = gps["speed_over_ground_meters_per_second"];
    if (speed.isDouble())
        parts.append(QStringLiteral("speed=%1 m/s").arg(speed.toDouble(), 0, 'f', 2));
    const QJsonValue heading = gps["heading_degrees"];
    if (heading.isDouble())
        parts.append(QStringLiteral("heading=%1 deg").arg(heading.toDouble(), 0, 'f', 2));
    const QJsonValue track = gps["track_degrees"];
    if (track.isDouble())
        parts.append(QStringLiteral("track=%1 deg").arg(track.toDouble(), 0, 'f', 2));
    return parts.join(QStringLiteral("; "));
}

static QString insPayloadDescription(const QJsonObject &annotation,
                                     const QString &existingComment)
{
    const QJsonObject ins = annotation[SigMFExtension::key("ins")].toObject();
    if (ins.isEmpty())
        return {};

    QStringList parts;
    const QJsonValue latitude = ins["latitude_degrees"];
    const QJsonValue longitude = ins["longitude_degrees"];
    if (latitude.isDouble() && longitude.isDouble()
        && !existingComment.contains(QStringLiteral("lat="))) {
        parts.append(QStringLiteral("lat=%1 lon=%2")
                         .arg(latitude.toDouble(), 0, 'f', 7)
                         .arg(longitude.toDouble(), 0, 'f', 7));
    }

    const QJsonValue altitude = ins["altitude_meters"];
    if (altitude.isDouble()
        && !existingComment.contains(QStringLiteral("alt="))) {
        parts.append(QStringLiteral("alt=%1 m")
                         .arg(altitude.toDouble(), 0, 'f', 2));
    }
    const QJsonValue speed = ins["speed_over_ground_meters_per_second"];
    if (speed.isDouble()
        && !existingComment.contains(QStringLiteral("speed="))) {
        parts.append(QStringLiteral("speed=%1 m/s")
                         .arg(speed.toDouble(), 0, 'f', 2));
    }
    const QJsonValue heading = ins["heading_degrees"];
    if (heading.isDouble()
        && !existingComment.contains(QStringLiteral("heading="))) {
        parts.append(QStringLiteral("heading=%1 deg")
                         .arg(heading.toDouble(), 0, 'f', 2));
    }
    const QJsonValue track = ins["track_degrees"];
    if (track.isDouble()
        && !existingComment.contains(QStringLiteral("track="))) {
        parts.append(QStringLiteral("track=%1 deg")
                         .arg(track.toDouble(), 0, 'f', 2));
    }
    return parts.join(QStringLiteral("; "));
}

static void suppressRedundantStateEvents(std::vector<Annotation> &annotations)
{
    const auto hasDerivedInterval = [&annotations](const Annotation &state,
                                                    const QString &event) {
        return std::any_of(
            annotations.begin(), annotations.end(),
            [&state, &event](const Annotation &candidate) {
                return candidate.event == event
                    && candidate.sampleRange.minimum == state.sampleRange.minimum;
            });
    };
    annotations.erase(
        std::remove_if(
            annotations.begin(), annotations.end(),
            [&hasDerivedInterval](const Annotation &annotation) {
                if (annotation.event != QStringLiteral("state_event"))
                    return false;
                if (annotation.label == QStringLiteral("Valid data disabled")) {
                    return hasDerivedInterval(
                        annotation, QStringLiteral("data_invalid"));
                }
                if (annotation.label == QStringLiteral("Calibration started")) {
                    return hasDerivedInterval(
                        annotation, QStringLiteral("calibration"));
                }
                return false;
            }),
        annotations.end());
}


class ComplexF32SampleAdapter : public SampleAdapter {
public:
    size_t sampleSize() override {
        return sizeof(std::complex<float>);
    }

    void copyRange(const void* const src, size_t start, size_t length, std::complex<float>* const dest) override {
        auto s = reinterpret_cast<const std::complex<float>*>(src);
        std::copy(&s[start], &s[start + length], dest);
    }
};

class ComplexF64SampleAdapter : public SampleAdapter {
public:
    size_t sampleSize() override {
        return sizeof(std::complex<double>);
    }

    void copyRange(const void* const src, size_t start, size_t length, std::complex<float>* const dest) override {
        auto s = reinterpret_cast<const std::complex<double>*>(src);
        std::transform(&s[start], &s[start + length], dest,
            [](const std::complex<double>& v) -> std::complex<float> {
                return { static_cast<float>(v.real()) , static_cast<float>(v.imag()) };
            }
        );
    }
};

class ComplexS32SampleAdapter : public SampleAdapter {
public:
    size_t sampleSize() override {
        return sizeof(std::complex<int32_t>);
    }

    void copyRange(const void* const src, size_t start, size_t length, std::complex<float>* const dest) override {
        auto s = reinterpret_cast<const std::complex<int32_t>*>(src);
        std::transform(&s[start], &s[start + length], dest,
            [](const std::complex<int32_t>& v) -> std::complex<float> {
                const float k = 1.0f / 2147483648.0f;
                return { v.real() * k, v.imag() * k };
            }
        );
    }
};

class ComplexS16SampleAdapter : public SampleAdapter {
public:
    size_t sampleSize() override {
        return sizeof(std::complex<int16_t>);
    }

    void copyRange(const void* const src, size_t start, size_t length, std::complex<float>* const dest) override {
        auto s = reinterpret_cast<const std::complex<int16_t>*>(src);
        std::transform(&s[start], &s[start + length], dest,
            [](const std::complex<int16_t>& v) -> std::complex<float> {
                const float k = 1.0f / 32768.0f;
                return { v.real() * k, v.imag() * k };
            }
        );
    }
};

class ComplexS8SampleAdapter : public SampleAdapter {
public:
    size_t sampleSize() override {
        return sizeof(std::complex<int8_t>);
    }

    void copyRange(const void* const src, size_t start, size_t length, std::complex<float>* const dest) override {
        auto s = reinterpret_cast<const std::complex<int8_t>*>(src);
        std::transform(&s[start], &s[start + length], dest,
            [](const std::complex<int8_t>& v) -> std::complex<float> {
                const float k = 1.0f / 128.0f;
                return { v.real() * k, v.imag() * k };
            }
        );
    }
};

class ComplexU8SampleAdapter : public SampleAdapter {
public:
    size_t sampleSize() override {
        return sizeof(std::complex<uint8_t>);
    }

    void copyRange(const void* const src, size_t start, size_t length, std::complex<float>* const dest) override {
        auto s = reinterpret_cast<const std::complex<uint8_t>*>(src);
        std::transform(&s[start], &s[start + length], dest,
            [](const std::complex<uint8_t>& v) -> std::complex<float> {
                const float k = 1.0f / 128.0f;
                return { (v.real() - 127.4f) * k, (v.imag() - 127.4f) * k };
            }
        );
    }
};

class RealF32SampleAdapter : public SampleAdapter {
public:
    size_t sampleSize() override {
        return sizeof(float);
    }

    void copyRange(const void* const src, size_t start, size_t length, std::complex<float>* const dest) override {
        auto s = reinterpret_cast<const float*>(src);
        std::transform(&s[start], &s[start + length], dest,
            [](const float& v) -> std::complex<float> {
                return {v, 0.0f};
            }
        );
    }
};

class RealF64SampleAdapter : public SampleAdapter {
public:
    size_t sampleSize() override {
        return sizeof(double);
    }

    void copyRange(const void* const src, size_t start, size_t length, std::complex<float>* const dest) override {
        auto s = reinterpret_cast<const double*>(src);
        std::transform(&s[start], &s[start + length], dest,
            [](const double& v) -> std::complex<float> {
                return {static_cast<float>(v), 0.0f};
            }
        );
    }
};

class RealS16SampleAdapter : public SampleAdapter {
public:
    size_t sampleSize() override {
        return sizeof(int16_t);
    }

    void copyRange(const void* const src, size_t start, size_t length, std::complex<float>* const dest) override {
        auto s = reinterpret_cast<const int16_t*>(src);
        std::transform(&s[start], &s[start + length], dest,
            [](const int16_t& v) -> std::complex<float> {
                const float k = 1.0f / 32768.0f;
                return { v * k, 0.0f };
            }
        );
    }
};

class RealS8SampleAdapter : public SampleAdapter {
public:
    size_t sampleSize() override {
        return sizeof(int8_t);
    }

    void copyRange(const void* const src, size_t start, size_t length, std::complex<float>* const dest) override {
        auto s = reinterpret_cast<const int8_t*>(src);
        std::transform(&s[start], &s[start + length], dest,
            [](const int8_t& v) -> std::complex<float> {
                const float k = 1.0f / 128.0f;
                return { v * k, 0.0f };
            }
        );
    }
};

class RealU8SampleAdapter : public SampleAdapter {
public:
    size_t sampleSize() override {
        return sizeof(uint8_t);
    }

    void copyRange(const void* const src, size_t start, size_t length, std::complex<float>* const dest) override {
        auto s = reinterpret_cast<const uint8_t*>(src);
        std::transform(&s[start], &s[start + length], dest,
            [](const uint8_t& v) -> std::complex<float> {
                const float k = 1.0f / 128.0f;
                return { (v - 127.4f) * k, 0 };
            }
        );
    }
};

InputSource::InputSource()
{
}

InputSource::~InputSource()
{
    cleanup();
}

void InputSource::cleanup()
{
    if (mmapData != nullptr) {
        inputFile->unmap(mmapData);
        mmapData = nullptr;
    }

    if (inputFile != nullptr) {
        delete inputFile;
        inputFile = nullptr;
    }
}

QJsonObject InputSource::readMetaData(const QString &filename)
{
    QFile datafile(filename);
    if (!datafile.open(QFile::ReadOnly | QIODevice::Text)) {
        throw std::runtime_error("Error while opening meta data file: " + datafile.errorString().toStdString());
    }

    QJsonDocument d = QJsonDocument::fromJson(datafile.readAll());
    datafile.close();
    auto root = d.object();

    if (!root.contains("global") || !root["global"].isObject()) {
        throw std::runtime_error("SigMF meta data is invalid (no global object found)");
    }

    auto global = root["global"].toObject();

    if (!global.contains("core:datatype") || !global["core:datatype"].isString()) {
        throw std::runtime_error("SigMF meta data does not specify a valid datatype");
    }


    auto datatype = global["core:datatype"].toString();
    _datatype = datatype;
    _realSignal = false;
    if (datatype.compare("cf32_le") == 0) {
        sampleAdapter = std::make_unique<ComplexF32SampleAdapter>();
    } else if (datatype.compare("ci32_le") == 0) {
        sampleAdapter = std::make_unique<ComplexS32SampleAdapter>();
    } else if (datatype.compare("ci16_le") == 0) {
        sampleAdapter = std::make_unique<ComplexS16SampleAdapter>();
    } else if (datatype.compare("ci8") == 0) {
        sampleAdapter = std::make_unique<ComplexS8SampleAdapter>();
    } else if (datatype.compare("cu8") == 0) {
        sampleAdapter = std::make_unique<ComplexU8SampleAdapter>();
    } else if (datatype.compare("rf32_le") == 0) {
        sampleAdapter = std::make_unique<RealF32SampleAdapter>();
        _realSignal = true;
    } else if (datatype.compare("ri16_le") == 0) {
        sampleAdapter = std::make_unique<RealS16SampleAdapter>();
        _realSignal = true;
    } else if (datatype.compare("ri8") == 0) {
        sampleAdapter = std::make_unique<RealS8SampleAdapter>();
        _realSignal = true;
    } else if (datatype.compare("ru8") == 0) {
        sampleAdapter = std::make_unique<RealU8SampleAdapter>();
        _realSignal = true;
    } else {
        throw std::runtime_error("SigMF meta data specifies unsupported datatype");
    }

    if (global.contains("core:num_channels") && jsonUInt(global, "core:num_channels") != 1)
        throw std::runtime_error("Interleaved multi-channel SigMF recordings are not supported; use a Collection");

    if (global.contains("core:sample_rate") && global["core:sample_rate"].isDouble()) {
        setSampleRate(global["core:sample_rate"].toDouble());
    }


    _collectionOffset = jsonUInt(global, "core:offset", 0);
    if (root.contains("captures") && root["captures"].isArray()) {
        auto captures = root["captures"].toArray();

        for (auto capture_ref : captures) {
            if (capture_ref.isObject()) {
                auto capture = capture_ref.toObject();
                const quint64 captureStart = jsonUInt(
                    capture, "core:sample_start", _collectionOffset);
                const size_t relativeStart = static_cast<size_t>(
                    captureStart > _collectionOffset
                        ? captureStart - _collectionOffset : 0);
                const QString utcTime = capture["core:datetime"].toString();
                qint64 unixSeconds = 0;
                qint64 fractionalPicoseconds = 0;
                if (parseUtcTimestamp(utcTime, unixSeconds,
                                      fractionalPicoseconds)) {
                    utcTimeAnchors.push_back(
                        {relativeStart, unixSeconds, fractionalPicoseconds});
                }
                if (capture.contains("core:frequency") && capture["core:frequency"].isDouble()) {
                    captureFrequencies.push_back({
                        relativeStart,
                        capture["core:frequency"].toDouble(),
                        utcTime,
                    });
                }
            } else {
                throw std::runtime_error("SigMF meta data is invalid (invalid capture object)");
            }
        }
    }
    std::stable_sort(captureFrequencies.begin(), captureFrequencies.end(),
                     [](const CaptureFrequency &a, const CaptureFrequency &b) {
                         return a.sample < b.sample;
                     });
    frequency = captureFrequencies.empty() ? 0.0 : captureFrequencies.front().frequency;

    if(root.contains("annotations") && root["annotations"].isArray()) {

        auto annotations = root["annotations"].toArray();
        bool calibrationActive = false;

        // PPS sample counts and capture datetimes are stable UTC/sample
        // anchors. Seed them before parsing navigation annotations so an INS
        // fix timestamp can be placed at measurement time instead of at the
        // later shared-context packet emission time.
        for (const auto &annotationRef : annotations) {
            if (!annotationRef.isObject())
                continue;
            const auto annotation = annotationRef.toObject();
            if (annotation[SigMFExtension::key("event")].toString()
                    != QStringLiteral("pps"))
                continue;
            const quint64 absoluteSample = jsonUInt(
                annotation, "core:sample_start", 0, true);
            if (absoluteSample < _collectionOffset)
                continue;
            qint64 unixSeconds = 0;
            qint64 fractionalPicoseconds = 0;
            const QString utcTime = annotation[SigMFExtension::key("datetime")].toString();
            if (parseUtcTimestamp(utcTime, unixSeconds,
                                  fractionalPicoseconds)) {
                utcTimeAnchors.push_back({
                    static_cast<size_t>(absoluteSample - _collectionOffset),
                    unixSeconds,
                    fractionalPicoseconds,
                });
            }
        }
        std::stable_sort(utcTimeAnchors.begin(), utcTimeAnchors.end(),
                         [](const UtcTimeAnchor &a, const UtcTimeAnchor &b) {
                             return a.sample < b.sample;
                         });

        for (auto annotation_ref : annotations) {
            if (annotation_ref.isObject()) {
                auto sigmf_annotation = annotation_ref.toObject();

                const quint64 sample_start = jsonUInt(sigmf_annotation, "core:sample_start", 0, true);

                if (sample_start < _collectionOffset)
                    continue;

                const size_t packetSample = static_cast<size_t>(
                    sample_start - _collectionOffset);
                size_t rel_sample_start = packetSample;

                auto label = sigmf_annotation["core:label"].toString();
                if (label.isEmpty()) {
                    label = sigmf_annotation["core:description"].toString();
                }

                auto comment = sigmf_annotation["core:comment"].toString();
                const bool manual = isManualAnnotation(sigmf_annotation);
                auto event = manual ? QStringLiteral("manual")
                                    : annotationEvent(sigmf_annotation, label);
                QString navigationFixTime;
                bool collectionPositioned = false;
                if (event == QStringLiteral("navigation")) {
                    navigationFixTime = sigmf_annotation[SigMFExtension::key("ins")]
                        .toObject()["fix_datetime"].toString();
                    qint64 fixSample = 0;
                    if (!navigationFixTime.isEmpty()) {
                        if (sampleAtUtcTime(navigationFixTime, fixSample)) {
                            if (fixSample >= 0) {
                                rel_sample_start = static_cast<size_t>(fixSample);
                            } else {
                                const quint64 samplesBeforeRecording =
                                    static_cast<quint64>(-(fixSample + 1)) + 1;
                                if (samplesBeforeRecording > _collectionOffset)
                                    continue;
                                // Preserve the measurement on the collection
                                // timeline even when this channel's IQ starts
                                // later.  AlignedSampleSource recognizes this
                                // as an already-global sample position.
                                rel_sample_start = static_cast<size_t>(
                                    _collectionOffset - samplesBeforeRecording);
                                collectionPositioned = true;
                            }
                        } else {
                            qint64 ignoredSeconds = 0;
                            qint64 ignoredPicoseconds = 0;
                            if (parseUtcTimestamp(navigationFixTime,
                                                  ignoredSeconds,
                                                  ignoredPicoseconds)
                                && !utcTimeAnchors.empty()
                                && sampleRate > 0.0) {
                                continue;
                            }
                        }
                    }
                }

                const size_t sample_count = static_cast<size_t>(jsonUInt(sigmf_annotation, "core:sample_count", 1));
                auto sampleRange = range_t<size_t>{rel_sample_start, rel_sample_start + std::max<size_t>(sample_count, 1)};

                const double centerFrequency = centerFrequencyAt(
                    collectionPositioned ? 0 : rel_sample_start);

                const double freq_lower_edge = sigmf_annotation.contains("core:freq_lower_edge")
                    ? sigmf_annotation["core:freq_lower_edge"].toDouble()
                    : centerFrequency - sampleRate / 2.0;
                const double freq_upper_edge = sigmf_annotation.contains("core:freq_upper_edge")
                    ? sigmf_annotation["core:freq_upper_edge"].toDouble()
                    : centerFrequency + sampleRate / 2.0;
                auto frequencyRange = range_t<double>{freq_lower_edge, freq_upper_edge};
                // tune_transition is a derived interval saying only that an
                // invalid-data window contained a frequency change. It does
                // not identify when the receiver tuned, and displaying it as
                // a long event obscures the useful state information. The
                // context annotation at the reported frequency change is the
                // precise marker InSpectrum should present instead.
                if (event == QStringLiteral("tune_transition"))
                    continue;
                if (event == QStringLiteral("context")) {
                    label = QStringLiteral("Frequency: %1")
                        .arg(conciseFrequency(centerFrequency));
                } else if (event == QStringLiteral("data_invalid")) {
                    label = QStringLiteral("Invalid data");
                } else if (event == QStringLiteral("calibration")) {
                    label = QStringLiteral("Calibration active");
                } else if (event == QStringLiteral("gps")) {
                    label = QStringLiteral("GPS update");
                } else if (event == QStringLiteral("state_event")) {
                    const QJsonObject indicators = sigmf_annotation[
                        SigMFExtension::key("vrt_state_event_indicators")].toObject();
                    if (indicators.isEmpty()
                        || !indicators["valid_data_enable"].toInt())
                        continue;
                    label = stateEventDescription(sigmf_annotation,
                                                  calibrationActive);
                    comment = QStringLiteral("valid_data=%1, calibration=%2")
                        .arg(indicators["valid_data_indicator"].toInt()
                                 ? QStringLiteral("enabled")
                                 : QStringLiteral("disabled"),
                             (indicators["user_defined"].toInt() & 0x01)
                                 ? QStringLiteral("active")
                                 : QStringLiteral("inactive"));
                }

                if (event == QStringLiteral("gps")
                    || (event == QStringLiteral("pps") && comment.isEmpty())) {
                    const QString decodedGPS = gpsPayloadDescription(sigmf_annotation);
                    if (!decodedGPS.isEmpty())
                        comment = decodedGPS;
                } else if (event == QStringLiteral("navigation")) {
                    const QString decodedINS =
                        insPayloadDescription(sigmf_annotation, comment);
                    if (!decodedINS.isEmpty()) {
                        if (!comment.isEmpty())
                            comment.append(QStringLiteral("; "));
                        comment.append(decodedINS);
                    }
                }

                QString utcTime =
                    sigmf_annotation[SigMFExtension::key("datetime")].toString();
                if (event == QStringLiteral("navigation")
                    && !navigationFixTime.isEmpty()) {
                    utcTime = navigationFixTime;
                }
                if (utcTime.isEmpty() && event == QStringLiteral("context")) {
                    const auto capture = std::find_if(
                        captureFrequencies.begin(), captureFrequencies.end(),
                        [rel_sample_start](const CaptureFrequency &candidate) {
                            return candidate.sample == rel_sample_start;
                        });
                    if (capture != captureFrequencies.end())
                        utcTime = capture->utcTime;
                }
                qint64 unixSeconds = 0;
                qint64 fractionalPicoseconds = 0;
                if (!collectionPositioned
                    && parseUtcTimestamp(utcTime, unixSeconds,
                                         fractionalPicoseconds)) {
                    utcTimeAnchors.push_back(
                        {rel_sample_start, unixSeconds, fractionalPicoseconds});
                }
                Annotation parsedAnnotation(
                    sampleRange, frequencyRange, label, comment, event,
                    centerFrequency, utcTime, packetSample,
                    sigmf_annotation[SigMFExtension::key("packet_datetime")].toString());
                if (manual)
                    parsedAnnotation.manualId = nextManualId++;
                parsedAnnotation.color =
                    sigmf_annotation[SigMFExtension::key("color")].toString();
                readPacketFields(sigmf_annotation, parsedAnnotation);
                if (collectionPositioned)
                    collectionAnnotations.push_back(std::move(parsedAnnotation));
                else
                    annotationList.push_back(std::move(parsedAnnotation));
            }
        }
    }

    suppressRedundantStateEvents(annotationList);

    std::stable_sort(utcTimeAnchors.begin(), utcTimeAnchors.end(),
                     [](const UtcTimeAnchor &a, const UtcTimeAnchor &b) {
                         return a.sample < b.sample;
                     });

    return root;
}

bool InputSource::sampleAtUtcTime(const QString &utcTime, qint64 &sample) const
{
    if (utcTimeAnchors.empty() || !(sampleRate > 0.0))
        return false;

    qint64 unixSeconds = 0;
    qint64 fractionalPicoseconds = 0;
    if (!parseUtcTimestamp(utcTime, unixSeconds, fractionalPicoseconds))
        return false;

    constexpr long double picosecondsPerSecond = 1000000000000.0L;
    const long double target = static_cast<long double>(unixSeconds)
        + static_cast<long double>(fractionalPicoseconds)
            / picosecondsPerSecond;
    const UtcTimeAnchor *nearest = &utcTimeAnchors.front();
    auto anchorTime = [](const UtcTimeAnchor &anchor) {
        return static_cast<long double>(anchor.unixSeconds)
            + static_cast<long double>(anchor.fractionalPicoseconds)
                / picosecondsPerSecond;
    };
    long double nearestDistance = std::abs(target - anchorTime(*nearest));
    for (const auto &anchor : utcTimeAnchors) {
        const long double distance = std::abs(target - anchorTime(anchor));
        if (distance < nearestDistance) {
            nearest = &anchor;
            nearestDistance = distance;
        }
    }

    const long double projected = static_cast<long double>(nearest->sample)
        + (target - anchorTime(*nearest))
            * static_cast<long double>(sampleRate);
    if (!std::isfinite(projected)
        || projected < static_cast<long double>(
            std::numeric_limits<qint64>::min())
        || projected > static_cast<long double>(
            std::numeric_limits<qint64>::max()))
        return false;
    sample = static_cast<qint64>(std::llround(projected));
    return true;
}

void InputSource::openFile(const char *filename)
{
    _collectionOffset = 0;
    captureFrequencies.clear();
    utcTimeAnchors.clear();
    frequency = 0.0;
    _datatype.clear();
    _realSignal = false;
    QFileInfo fileInfo(filename);
    std::string suffix = std::string(fileInfo.suffix().toLower().toUtf8().constData());
    if (_fmt != "") { suffix = _fmt; } // allow fmt override
    if ((suffix == "cfile") || (suffix == "cf32")  || (suffix == "fc32")) {
        sampleAdapter = std::make_unique<ComplexF32SampleAdapter>();
    }
    else if ((suffix == "cf64")  || (suffix == "fc64")) {
        sampleAdapter = std::make_unique<ComplexF64SampleAdapter>();
    }
    else if ((suffix == "cs32") || (suffix == "sc32") || (suffix == "c32")) {
        sampleAdapter = std::make_unique<ComplexS32SampleAdapter>();
    }
    else if ((suffix == "cs16") || (suffix == "sc16") || (suffix == "c16")) {
        sampleAdapter = std::make_unique<ComplexS16SampleAdapter>();
    }
    else if ((suffix == "cs8") || (suffix == "sc8") || (suffix == "c8")) {
        sampleAdapter = std::make_unique<ComplexS8SampleAdapter>();
    }
    else if ((suffix == "cu8") || (suffix == "uc8")) {
        sampleAdapter = std::make_unique<ComplexU8SampleAdapter>();
    }
    else if (suffix == "f32") {
        sampleAdapter = std::make_unique<RealF32SampleAdapter>();
        _realSignal = true;
    }
    else if (suffix == "f64") {
        sampleAdapter = std::make_unique<RealF64SampleAdapter>();
        _realSignal = true;
    }
    else if (suffix == "s16") {
        sampleAdapter = std::make_unique<RealS16SampleAdapter>();
        _realSignal = true;
    }
    else if (suffix == "s8") {
        sampleAdapter = std::make_unique<RealS8SampleAdapter>();
        _realSignal = true;
    }
    else if (suffix == "u8") {
        sampleAdapter = std::make_unique<RealU8SampleAdapter>();
        _realSignal = true;
    }
    else {
        sampleAdapter = std::make_unique<ComplexF32SampleAdapter>();
    }

    QString dataFilename;

    annotationList.clear();
    collectionAnnotations.clear();
    metaFilename.clear();
    collectionFilename.clear();
    collectionBasename.clear();
    annotationsChanged = false;
    _metadata = QJsonObject();

    if (suffix == "sigmf-meta" || suffix == "sigmf-data" || suffix == "sigmf-") {
        dataFilename = fileInfo.path() + "/" + fileInfo.completeBaseName() + ".sigmf-data";
        metaFilename = fileInfo.path() + "/" + fileInfo.completeBaseName() + ".sigmf-meta";
        auto metaData = readMetaData(metaFilename);
        _metadata = metaData;
        QFile datafile(dataFilename);
        if (!datafile.open(QFile::ReadOnly | QIODevice::Text)) {
            auto global = metaData["global"].toObject();
            if (global.contains("core:dataset")) {
                auto datasetfilename = global["core:dataset"].toString();
                if(QFileInfo(datasetfilename).isAbsolute()){
                    dataFilename = datasetfilename;
                }
                else{
                    dataFilename = fileInfo.path() + "/" + datasetfilename;
                }
            }
        }
    }
    else if (suffix == "sigmf") {
        throw std::runtime_error("SigMF archives are not supported. Consider extracting a recording.");
    }
    else {
        dataFilename = filename;
    }

    auto file = std::make_unique<QFile>(dataFilename);
    if (!file->open(QFile::ReadOnly)) {
        throw std::runtime_error(file->errorString().toStdString());
    }

    auto size = file->size();
    sampleCount = size / sampleAdapter->sampleSize();

    auto data = file->map(0, size);
    if (data == nullptr)
        throw std::runtime_error("Error mmapping file");

    cleanup();

    inputFile = file.release();
    mmapData = data;

    invalidate();
}

void InputSource::setSampleRate(double rate)
{
    sampleRate = rate;
    invalidate();
}

double InputSource::rate()
{
    return sampleRate;
}

double InputSource::centerFrequencyAt(size_t sample)
{
    double result = frequency;
    for (const auto &capture : captureFrequencies) {
        if (capture.sample > sample)
            break;
        result = capture.frequency;
    }
    return result;
}

bool InputSource::centerFrequencyRange(double &minimumHz,
                                       double &maximumHz) const
{
    if (captureFrequencies.empty())
        return false;
    const auto extrema = std::minmax_element(
        captureFrequencies.begin(), captureFrequencies.end(),
        [](const CaptureFrequency &left, const CaptureFrequency &right) {
            return left.frequency < right.frequency;
        });
    minimumHz = extrema.first->frequency;
    maximumHz = extrema.second->frequency;
    return true;
}

QString InputSource::utcTimeAt(size_t sample) const
{
    if (utcTimeAnchors.empty() || !(sampleRate > 0.0))
        return QString();

    const UtcTimeAnchor *nearest = &utcTimeAnchors.front();
    auto distanceFrom = [sample](const UtcTimeAnchor &anchor) {
        return sample >= anchor.sample ? sample - anchor.sample
                                       : anchor.sample - sample;
    };
    size_t nearestDistance = distanceFrom(*nearest);
    for (const auto &anchor : utcTimeAnchors) {
        const size_t distance = distanceFrom(anchor);
        if (distance < nearestDistance) {
            nearest = &anchor;
            nearestDistance = distance;
        }
    }

    const long double sampleDelta = sample >= nearest->sample
        ? static_cast<long double>(sample - nearest->sample)
        : -static_cast<long double>(nearest->sample - sample);
    constexpr long double picosecondsPerSecond = 1000000000000.0L;
    const long double totalFractionalPicoseconds =
        static_cast<long double>(nearest->fractionalPicoseconds)
        + sampleDelta * picosecondsPerSecond
            / static_cast<long double>(sampleRate);
    qint64 secondAdjustment = static_cast<qint64>(
        std::floor(totalFractionalPicoseconds / picosecondsPerSecond));
    qint64 fractionalPicoseconds = static_cast<qint64>(std::llround(
        totalFractionalPicoseconds
        - static_cast<long double>(secondAdjustment) * picosecondsPerSecond));
    if (fractionalPicoseconds >= static_cast<qint64>(picosecondsPerSecond)) {
        fractionalPicoseconds = 0;
        ++secondAdjustment;
    }

    const QDateTime dateTime = QDateTime::fromSecsSinceEpoch(
        nearest->unixSeconds + secondAdjustment, Qt::UTC);
    if (!dateTime.isValid())
        return QString();
    QString result = dateTime.toString(QStringLiteral("yyyy-MM-dd'T'HH:mm:ss"));
    if (fractionalPicoseconds != 0) {
        QString fraction = QString::number(fractionalPicoseconds)
            .rightJustified(12, QLatin1Char('0'));
        while (fraction.endsWith(QLatin1Char('0')))
            fraction.chop(1);
        result += QLatin1Char('.') + fraction;
    }
    return result + QLatin1Char('Z');
}

std::unique_ptr<std::complex<float>[]> InputSource::getSamples(size_t start, size_t length)
{
    if (inputFile == nullptr)
        return nullptr;

    if (mmapData == nullptr)
        return nullptr;

    if (start > sampleCount || length > sampleCount - start)
        return nullptr;

    auto dest = std::make_unique<std::complex<float>[]>(length);
    sampleAdapter->copyRange(mmapData, start, length, dest.get());

    return dest;
}

void InputSource::setFormat(std::string fmt){
    _fmt = fmt;
}

int InputSource::addManualAnnotation(size_t sampleStart, size_t sampleCount,
                                     double lowerHz, double upperHz,
                                     const QString &label, const QString &comment)
{
    Annotation annotation(
        range_t<size_t>{sampleStart, sampleStart + std::max<size_t>(sampleCount, 1)},
        range_t<double>{lowerHz, upperHz}, label, comment, QStringLiteral("manual"),
        centerFrequencyAt(sampleStart));
    annotation.manualId = nextManualId++;
    annotationList.push_back(annotation);
    annotationsChanged = true;
    return annotation.manualId;
}

bool InputSource::updateManualAnnotation(int id, const QString &label,
                                         const QString &comment)
{
    for (auto &annotation : annotationList) {
        if (annotation.manualId != id)
            continue;
        annotation.label = label;
        annotation.comment = comment;
        annotationsChanged = true;
        return true;
    }
    return false;
}

bool InputSource::removeManualAnnotation(int id)
{
    const auto found = std::find_if(
        annotationList.begin(), annotationList.end(),
        [id](const Annotation &annotation) { return annotation.manualId == id; });
    if (id < 0 || found == annotationList.end())
        return false;
    annotationList.erase(found);
    annotationsChanged = true;
    return true;
}

bool InputSource::setManualAnnotationExtent(int id, size_t sampleStart, size_t sampleCount,
                                            double lowerHz, double upperHz)
{
    for (auto &annotation : annotationList) {
        if (id < 0 || annotation.manualId != id)
            continue;
        annotation.sampleRange = {sampleStart, sampleStart + std::max<size_t>(sampleCount, 1)};
        annotation.packetSample = sampleStart;
        annotation.frequencyRange = {lowerHz, upperHz};
        annotation.centerFrequency = centerFrequencyAt(sampleStart);
        annotationsChanged = true;
        return true;
    }
    return false;
}

void InputSource::setCollectionReference(const QString &collection,
                                         const QString &basename)
{
    collectionFilename = collection;
    collectionBasename = basename;
}

// The first save keeps the file as it was before inspectrum-mc changed it.
static void writeWithBackup(const QString &filename, const QByteArray &contents)
{
    const QString backup = filename + QStringLiteral(".bak");
    if (!QFile::exists(backup) && !QFile::copy(filename, backup))
        throw std::runtime_error(
            QString("Unable to back up %1 before saving").arg(filename).toStdString());
    QSaveFile file(filename);
    if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size()
        || !file.commit())
        throw std::runtime_error(
            QString("Unable to save %1: %2").arg(filename, file.errorString()).toStdString());
}

static void updateCollectionHash(const QString &collectionFilename,
                                 const QString &basename, const QByteArray &metadata)
{
    QFile file(collectionFilename);
    if (!file.open(QFile::ReadOnly))
        throw std::runtime_error(
            QString("Unable to open %1").arg(collectionFilename).toStdString());
    QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    file.close();

    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(metadata, QCryptographicHash::Sha512).toHex());
    QJsonObject collection = root["collection"].toObject();
    QJsonArray streams = collection["core:streams"].toArray();
    bool found = false;
    for (int index = 0; index < streams.size(); ++index) {
        if (streams[index].isObject()) {
            QJsonObject stream = streams[index].toObject();
            if (stream["name"].toString() != basename)
                continue;
            stream["hash"] = hash;
            streams[index] = stream;
            found = true;
        } else if (streams[index].isArray()) {
            QJsonArray stream = streams[index].toArray();
            if (stream.size() != 2 || stream[0].toString() != basename)
                continue;
            stream[1] = hash;
            streams[index] = stream;
            found = true;
        }
    }
    if (!found)
        throw std::runtime_error(
            QString("%1 does not list %2").arg(collectionFilename, basename).toStdString());
    collection["core:streams"] = streams;
    root["collection"] = collection;
    writeWithBackup(collectionFilename, QJsonDocument(root).toJson(QJsonDocument::Indented));
}

void InputSource::saveAnnotations()
{
    if (metaFilename.isEmpty())
        throw std::runtime_error("Annotations can be saved only into a SigMF recording");

    std::vector<QJsonObject> annotations;
    for (const auto &value : _metadata["annotations"].toArray()) {
        if (!isManualAnnotation(value.toObject()))
            annotations.push_back(value.toObject());
    }
    for (const auto &annotation : annotationList) {
        if (annotation.manualId < 0)
            continue;
        QJsonObject saved{
            {"core:sample_start",
             static_cast<qint64>(annotation.sampleRange.minimum + _collectionOffset)},
            {"core:sample_count",
             static_cast<qint64>(annotation.sampleRange.maximum - annotation.sampleRange.minimum)},
            {"core:freq_lower_edge", annotation.frequencyRange.minimum},
            {"core:freq_upper_edge", annotation.frequencyRange.maximum},
            {"core:label", annotation.label},
            {"core:generator", manualAnnotationGenerator},
        };
        if (!annotation.comment.isEmpty())
            saved["core:comment"] = annotation.comment;
        annotations.push_back(saved);
    }
    // SigMF requires annotations in sample_start order.
    std::stable_sort(annotations.begin(), annotations.end(),
                     [](const QJsonObject &left, const QJsonObject &right) {
                         return jsonUInt(left, "core:sample_start")
                             < jsonUInt(right, "core:sample_start");
                     });

    QJsonArray sorted;
    for (const auto &annotation : annotations)
        sorted.append(annotation);
    QJsonObject root = _metadata;
    root["annotations"] = sorted;
    const QByteArray contents = QJsonDocument(root).toJson(QJsonDocument::Indented);
    writeWithBackup(metaFilename, contents);
    if (!collectionFilename.isEmpty())
        updateCollectionHash(collectionFilename, collectionBasename, contents);
    _metadata = root;
    annotationsChanged = false;
}
