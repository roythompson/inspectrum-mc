/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "metadatapanel.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QJsonDocument>
#include <QTreeWidget>

#include <iostream>
#include <stdexcept>

static void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

static QJsonObject parse(const char *json)
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError)
        throw std::runtime_error("test metadata is not valid JSON");
    return document.object();
}

static QTreeWidgetItem *child(QTreeWidgetItem *parent, const QString &key)
{
    if (!parent)
        return nullptr;
    for (int index = 0; index < parent->childCount(); ++index) {
        if (parent->child(index)->text(0) == key)
            return parent->child(index);
    }
    return nullptr;
}

static QString value(QTreeWidgetItem *parent, const QString &key)
{
    auto item = child(parent, key);
    return item ? item->text(1) : QStringLiteral("<missing>");
}

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    try {
        const QJsonObject rev9 = parse(R"json({
            "annotations": [],
            "captures": [{
                "capture_details:acq_scale_factor": 1.0,
                "capture_details:acquisition_bandwidth": 20000000.0,
                "capture_details:gain": 35.0,
                "capture_details:start_capture": "2026-12-04T00:16:21.808623Z",
                "core:frequency": 2430000000.0,
                "core:sample_start": 0
            }],
            "global": {
                "core:datatype": "ci16_le",
                "core:extensions": [
                    {"name": "capture_details", "optional": true, "version": "1.0.0"}
                ],
                "core:hw": "BaRD MSFE3 (adi)",
                "core:sample_rate": 20000000.0,
                "core:version": "1.0.0"
            }
        })json");

        MetadataPanel panel(QStringLiteral("Metadata"), nullptr);
        auto tree = panel.findChild<QTreeWidget *>("metadataTree");
        require(tree != nullptr, "metadata tree was not created");

        panel.setRecordings({{QStringLiteral("rev9_2430M_g35"), rev9}});
        require(tree->topLevelItemCount() == 1
                    && tree->topLevelItem(0)->text(0) == "rev9_2430M_g35",
                "recording was not listed by its label");
        auto recording = tree->topLevelItem(0);
        auto global = child(recording, "Global");
        auto capture = child(recording, "Capture 0 — sample 0");
        require(global != nullptr && capture != nullptr,
                "Global and Capture sections were not shown");
        require(child(recording, "annotations") == nullptr
                    && child(recording, "Annotations") == nullptr,
                "annotations belong to the Annotations panel, not this one");

        require(value(global, "core:hw") == "BaRD MSFE3 (adi)",
                "string value was not shown");
        require(value(capture, "capture_details:gain") == "35",
                "extension key in a capture was not shown");
        require(value(capture, "capture_details:start_capture")
                    == "2026-12-04T00:16:21.808623Z",
                "extension string value was not shown");
        require(value(capture, "core:frequency") == "2430000000"
                    && value(capture, "capture_details:acquisition_bandwidth")
                        == "20000000"
                    && value(capture, "capture_details:acq_scale_factor") == "1",
                "whole-number values were not shown as plain integers");
        if (value(global, "core:sample_rate") != "20000000") {
            std::cerr << "core:sample_rate shown as "
                      << value(global, "core:sample_rate").toStdString() << std::endl;
        }

        auto extensions = child(global, "core:extensions");
        require(extensions != nullptr && extensions->text(1) == "[1 item]"
                    && value(child(extensions, "[0]"), "name") == "capture_details"
                    && value(child(extensions, "[0]"), "optional") == "true",
                "arrays and objects were not shown as expandable nodes");
        require(global->isExpanded() && capture->isExpanded()
                    && !extensions->isExpanded(),
                "sections should open expanded with nested values collapsed");

        auto copyAction = panel.findChild<QAction *>("copyMetadataValueAction");
        require(copyAction != nullptr, "copy action was not available");
        tree->setCurrentItem(child(capture, "capture_details:start_capture"));
        copyAction->trigger();
        require(QApplication::clipboard()->text() == "2026-12-04T00:16:21.808623Z",
                "copy did not place the selected value on the clipboard");

        const QJsonObject fractional = parse(R"json({
            "global": {"core:datatype": "cf32_le", "core:sample_rate": 0.5},
            "captures": [
                {"core:sample_start": 0},
                {"core:sample_start": 4096, "core:frequency": 915000000.25}
            ]
        })json");
        panel.setRecordings({
            {QStringLiteral("Channel A"), fractional},
            {QStringLiteral("raw.cf32"), QJsonObject()},
        });
        require(tree->topLevelItemCount() == 2,
                "reloading did not replace the previous recordings");
        auto channelA = tree->topLevelItem(0);
        require(value(child(channelA, "Global"), "core:sample_rate") == "0.5"
                    && value(child(channelA, "Capture 1 — sample 4096"),
                             "core:frequency") == "915000000.25",
                "fractional values or later captures were not shown");
        require(tree->topLevelItem(1)->text(1) == "No SigMF metadata"
                    && tree->topLevelItem(1)->childCount() == 0,
                "a file without metadata was not marked as such");
    } catch (const std::exception &error) {
        std::cerr << "metadatapanel_test failed: " << error.what() << std::endl;
        return 1;
    }
    return 0;
}
