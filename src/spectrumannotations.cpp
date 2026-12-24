/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumannotations.h"

#include <algorithm>
#include <cmath>

bool isDrawnAsBox(const Annotation &annotation)
{
    const QString &event = annotation.event;
    return event != QLatin1String("tune_transition") && event != QLatin1String("data_invalid")
        && event != QLatin1String("calibration") && event != QLatin1String("context")
        && event != QLatin1String("state_event");
}

QColor annotationColor(const Annotation &annotation)
{
    const QColor own(annotation.color);
    if (own.isValid())
        return own;
    // The spectrogram's colours for the events it draws as boxes.
    if (annotation.event == QLatin1String("gap"))
        return QColor(255, 0, 200);
    return QColor(Qt::white);
}

std::vector<AnnotationBox> annotationBoxes(const std::vector<Annotation> &annotations, bool filterOn,
                                           const QSet<int> &visibleIndices, const SpectrumGrid &grid)
{
    std::vector<AnnotationBox> boxes;
    const double firstSample = static_cast<double>(grid.firstSample);
    const double samples = grid.rows * grid.samplesPerRow;
    const double band = grid.highestOffsetHz - grid.lowestOffsetHz;
    if (!(samples > 0.0) || !(band > 0.0))
        return boxes;
    for (size_t index = 0; index < annotations.size(); ++index) {
        const Annotation &annotation = annotations[index];
        if (!isDrawnAsBox(annotation) || (filterOn && !visibleIndices.contains(static_cast<int>(index))))
            continue;
        const double z0 = (annotation.sampleRange.minimum - firstSample) / samples;
        const double z1 = (annotation.sampleRange.maximum - firstSample) / samples;
        const double x0 =
            (annotation.frequencyRange.minimum - annotation.centerFrequency - grid.lowestOffsetHz) / band;
        const double x1 =
            (annotation.frequencyRange.maximum - annotation.centerFrequency - grid.lowestOffsetHz) / band;
        if (z1 < 0.0 || z0 > 1.0 || x1 < 0.0 || x0 > 1.0)
            continue;
        AnnotationBox box;
        box.x0 = static_cast<float>(std::max(0.0, x0));
        box.x1 = static_cast<float>(std::min(1.0, x1));
        box.z0 = static_cast<float>(std::max(0.0, z0));
        box.z1 = static_cast<float>(std::min(1.0, z1));
        box.color = annotationColor(annotation);
        box.label = annotation.label;
        box.comment = annotation.comment;
        box.transmitter = annotationTransmitter(annotation);
        box.index = static_cast<int>(index);
        boxes.push_back(box);
    }
    return boxes;
}

std::vector<QVector3D> drapedOutline(const AnnotationBox &box, const SpectrumHeightField &field)
{
    constexpr int stepsPerEdge = 80;
    std::vector<QVector3D> points;
    points.reserve(4 * stepsPerEdge);
    const auto add = [&](float x, float z) { points.emplace_back(x, field.heightAt(x, z), z); };
    for (int step = 0; step < stepsPerEdge; ++step) {
        const float along = static_cast<float>(step) / stepsPerEdge;
        add(box.x0 + (box.x1 - box.x0) * along, box.z0);
    }
    for (int step = 0; step < stepsPerEdge; ++step) {
        const float along = static_cast<float>(step) / stepsPerEdge;
        add(box.x1, box.z0 + (box.z1 - box.z0) * along);
    }
    for (int step = 0; step < stepsPerEdge; ++step) {
        const float along = static_cast<float>(step) / stepsPerEdge;
        add(box.x1 - (box.x1 - box.x0) * along, box.z1);
    }
    for (int step = 0; step < stepsPerEdge; ++step) {
        const float along = static_cast<float>(step) / stepsPerEdge;
        add(box.x0, box.z1 - (box.z1 - box.z0) * along);
    }
    // A box's sides usually lie on its signal's own spectral edges, where the surface is spiky.
    constexpr int half = 8;
    const int count = static_cast<int>(points.size());
    // Slide the same circular smoothing window over the four edges.
    // Accumulate in double to avoid drift over long outlines.
    double sum = 0;
    for (int offset = -half; offset <= half; ++offset)
        sum += points[(offset + count) % count].y();
    std::vector<QVector3D> outline(points);
    for (int index = 0; index < count; ++index) {
        outline[index].setY(static_cast<float>(sum / (2 * half + 1)) + annotationLift);
        sum -= points[(index + count - half) % count].y();
        sum += points[(index + half + 1) % count].y();
    }
    return outline;
}

std::array<QVector3D, 8> cageCorners(const AnnotationBox &box, float heightScale)
{
    std::array<QVector3D, 8> corners;
    const float xs[4] = {box.x0, box.x1, box.x1, box.x0};
    const float zs[4] = {box.z0, box.z0, box.z1, box.z1};
    for (int corner = 0; corner < 4; ++corner) {
        corners[corner] = QVector3D(xs[corner], 0.0f, zs[corner]);
        corners[corner + 4] = QVector3D(xs[corner], heightScale, zs[corner]);
    }
    return corners;
}

int annotationBoxAt(const std::vector<AnnotationBox> &boxes, int rows, int columns, int row, int column)
{
    if (rows <= 0 || columns <= 0)
        return -1;
    const float x = (column + 0.5f) / columns;
    const float z = (row + 0.5f) / rows;
    int found = -1;
    float smallest = 0.0f;
    for (size_t index = 0; index < boxes.size(); ++index) {
        const AnnotationBox &box = boxes[index];
        if (x < box.x0 || x > box.x1 || z < box.z0 || z > box.z1)
            continue;
        const float area = (box.x1 - box.x0) * (box.z1 - box.z0);
        if (found < 0 || area < smallest) {
            found = static_cast<int>(index);
            smallest = area;
        }
    }
    return found;
}

float annotationLabelHeight(SpectrumLayout layout, int surfaces, float heightScale)
{
    // Stacked layers are 0.08 apart, so a label there sits halfway into the gap.
    const bool stacked = layout == SpectrumLayout::Stacked && surfaces > 1;
    return heightScale + (stacked ? stackedGap / 2 : 0.10f);
}

float annotationLabelCeiling(SpectrumLayout layout, int surfaces, int index, float heightScale)
{
    if (layout != SpectrumLayout::Stacked || surfaces < 2 || index < 1)
        return 0.0f;
    return heightScale + stackedGap;
}

QString annotationTransmitter(const Annotation &annotation)
{
    if (!annotation.transmitterId.isEmpty())
        return annotation.transmitterId;
    for (const QString &field : annotationLabelLines(annotation.label)) {
        if (field.startsWith(QLatin1String("TX ")))
            return field.mid(3).trimmed();
    }
    return QString();
}

QHash<QString, QColor> transmitterColors(const std::vector<const std::vector<Annotation> *> &channels)
{
    std::vector<std::pair<size_t, QString>> sightings;
    for (const std::vector<Annotation> *annotations : channels) {
        for (const Annotation &annotation : *annotations) {
            const QString transmitter = isDrawnAsBox(annotation) ? annotationTransmitter(annotation) : QString();
            if (!transmitter.isEmpty())
                sightings.emplace_back(annotation.sampleRange.minimum, transmitter);
        }
    }
    std::sort(sightings.begin(), sightings.end());
    QHash<QString, QColor> colors;
    for (const auto &sighting : sightings) {
        if (colors.contains(sighting.second))
            continue;
        // Golden-angle steps keep each new hue far from those given out just before it.
        const int hue = static_cast<int>(std::fmod(colors.size() * 137.508, 360.0));
        colors.insert(sighting.second, QColor::fromHsl(hue, 210, colors.size() % 2 ? 170 : 135));
    }
    return colors;
}

void colorByTransmitter(std::vector<AnnotationBox> &boxes, const QHash<QString, QColor> &colors)
{
    for (AnnotationBox &box : boxes)
        box.color = colors.value(box.transmitter, noTransmitterColor);
}

QStringList annotationLabelLines(const QString &label)
{
    QStringList lines;
    for (const QString &field : label.split(QStringLiteral(" | "))) {
        const QString line = field.trimmed();
        if (!line.isEmpty())
            lines.push_back(line);
    }
    return lines;
}

std::vector<int> placeLabels(const std::vector<LabelCandidate> &candidates)
{
    std::vector<int> order(candidates.size());
    for (size_t index = 0; index < order.size(); ++index)
        order[index] = static_cast<int>(index);
    std::stable_sort(order.begin(), order.end(),
                     [&](int a, int b) { return candidates[a].distance < candidates[b].distance; });
    std::vector<int> kept;
    for (int index : order) {
        const QRectF &rect = candidates[index].rect;
        const bool clashes = std::any_of(kept.begin(), kept.end(),
                                         [&](int other) { return candidates[other].rect.intersects(rect); });
        if (!clashes)
            kept.push_back(index);
    }
    return kept;
}
