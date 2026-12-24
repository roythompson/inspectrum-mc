/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrum3doverlay.h"

#include <QEvent>
#include <QFontMetrics>
#include <QLineF>
#include <QPainter>
#include <QPolygonF>
#include <algorithm>
#include <array>
#include <cmath>

namespace {

// How far labels sit outside the surface, in surface units.
constexpr float labelOffset = 0.06f;
constexpr int pixelsPerLabel = 110;

class Projector
{
public:
    Projector(const QMatrix4x4 &viewProjection, QSizeF size)
        : viewProjection(viewProjection), size(size) {}

    // False for a point behind the camera.
    bool project(QVector3D point, QPointF &pixel) const
    {
        const QVector4D clip = viewProjection * QVector4D(point, 1.0f);
        if (clip.w() <= 1e-6f)
            return false;
        pixel = QPointF((clip.x() / clip.w() + 1.0) / 2.0 * size.width(),
                        (1.0 - clip.y() / clip.w()) / 2.0 * size.height());
        return true;
    }

    // Enough labels to fill the axis's length on screen without crowding.
    int labelCount(QVector3D from, QVector3D to) const
    {
        QPointF a;
        QPointF b;
        if (!project(from, a) || !project(to, b))
            return 2;
        return qBound(2, static_cast<int>(std::hypot(b.x() - a.x(), b.y() - a.y()) / pixelsPerLabel), 8);
    }

private:
    QMatrix4x4 viewProjection;
    QSizeF size;
};

void drawLabel(QPainter &painter, QPointF centre, const QString &text)
{
    const QRectF box(centre.x() - 80, centre.y() - 10, 160, 20);
    painter.setPen(QColor(0, 0, 0, 200));
    painter.drawText(box.translated(1, 1), Qt::AlignCenter, text);
    painter.setPen(QColor(235, 235, 235));
    painter.drawText(box, Qt::AlignCenter, text);
}

void drawLine(QPainter &painter, const Projector &projector, QVector3D from, QVector3D to)
{
    QPointF a;
    QPointF b;
    if (projector.project(from, a) && projector.project(to, b))
        painter.drawLine(a, b);
}

}

void paintSpectrumAxes(QPainter &painter, QSizeF size, const QMatrix4x4 &viewProjection,
                       QVector3D eye, const SpectrumAxesScene &scene)
{
    paintSpectrumAxes(painter, size, viewProjection, eye, scene, eye.x() < 0.5f);
}

void paintSpectrumAxes(QPainter &painter, QSizeF size, const QMatrix4x4 &viewProjection,
                       QVector3D eye, const SpectrumAxesScene &scene, bool eyeOnLeft)
{
    if (!scene.valid)
        return;
    const Projector projector(viewProjection, size);
    painter.setRenderHint(QPainter::Antialiasing);
    QFont font = painter.font();
    font.setPointSizeF(std::max(8.0, font.pointSizeF() - 1.0));
    painter.setFont(font);
    const QPen axisPen(QColor(235, 235, 235, 170), 1.0);

    // Put each axis on the edge nearest the camera, so the surface doesn't hide it.
    const float frequencyEdgeZ = eye.z() > 0.5f ? 1.0f : 0.0f;
    const float frequencyOutward = frequencyEdgeZ > 0.5f ? labelOffset : -labelOffset;
    const float timeEdgeX = eyeOnLeft ? 0.0f : 1.0f;
    const float timeOutward = timeEdgeX > 0.5f ? labelOffset : -labelOffset;
    const float powerX = 1.0f - timeEdgeX;
    const float powerOutward = powerX > 0.5f ? labelOffset : -labelOffset;
    const SpectrumAxesParts &parts = scene.parts;
    QPointF pixel;

    if (!scene.channelLabel.isEmpty() && parts.labelBesideSurface) {
        QFont bold = font;
        bold.setBold(true);
        painter.setFont(bold);
        // Stacked layers are named at their top front corner, side-by-side surfaces under their front edge.
        const QVector3D anchor = parts.labelAtLayerCorner
            ? QVector3D(timeEdgeX + timeOutward * 2.2f, scene.heightScale, frequencyEdgeZ)
            : QVector3D(0.5f, 0.0f, frequencyEdgeZ + frequencyOutward * 3.2f);
        if (projector.project(anchor, pixel))
            drawLabel(painter, pixel, scene.channelLabel);
        painter.setFont(font);
    } else if (!scene.channelLabel.isEmpty()) {
        QFont bold = font;
        bold.setBold(true);
        painter.setFont(bold);
        const QRectF box(10, 6, size.width() - 20, 22);
        painter.setPen(QColor(0, 0, 0, 200));
        painter.drawText(box.translated(1, 1), Qt::AlignLeft | Qt::AlignVCenter, scene.channelLabel);
        painter.setPen(QColor(235, 235, 235));
        painter.drawText(box, Qt::AlignLeft | Qt::AlignVCenter, scene.channelLabel);
        painter.setFont(font);
    }

    const SpectrumGridAxes &axes = scene.axes;
    painter.setPen(axisPen);
    if (parts.frequency)
        drawLine(painter, projector, {0, 0, frequencyEdgeZ}, {1, 0, frequencyEdgeZ});
    if (parts.time)
        drawLine(painter, projector, {timeEdgeX, 0, 0}, {timeEdgeX, 0, 1});
    if (parts.power != PowerScale::None)
        drawLine(painter, projector, {powerX, 0, frequencyEdgeZ},
                 {powerX, scene.heightScale, frequencyEdgeZ});

    const int frequencyCount = projector.labelCount({0, 0, frequencyEdgeZ}, {1, 0, frequencyEdgeZ});
    for (const AxisTick &tick : parts.frequency
             ? frequencyTicks(axes.lowHz, axes.highHz, scene.signedFrequency, frequencyCount)
             : std::vector<AxisTick>()) {
        const float x = static_cast<float>(tick.fraction);
        painter.setPen(axisPen);
        drawLine(painter, projector, {x, 0, frequencyEdgeZ}, {x, 0, frequencyEdgeZ + frequencyOutward / 3});
        if (projector.project({x, 0, frequencyEdgeZ + frequencyOutward}, pixel))
            drawLabel(painter, pixel, tick.text);
    }

    const int timeCount = projector.labelCount({timeEdgeX, 0, 0}, {timeEdgeX, 0, 1});
    for (const AxisTick &tick : parts.time ? timeTicks(axes.firstSeconds, axes.lastSeconds, timeCount)
                                           : std::vector<AxisTick>()) {
        const float z = static_cast<float>(tick.fraction);
        painter.setPen(axisPen);
        drawLine(painter, projector, {timeEdgeX, 0, z}, {timeEdgeX + timeOutward / 3, 0, z});
        if (projector.project({timeEdgeX + timeOutward * 1.6f, 0, z}, pixel))
            drawLabel(painter, pixel, tick.text);
    }

    if (scene.heightScale > 0.0f && parts.power != PowerScale::None) {
        const int powerCount = projector.labelCount({powerX, 0, frequencyEdgeZ},
                                                    {powerX, scene.heightScale, frequencyEdgeZ});
        const std::vector<AxisTick> ends{
            {0.0, QString::number(scene.powerMin) + QStringLiteral(" dB")},
            {1.0, QString::number(scene.powerMax) + QStringLiteral(" dB")}};
        for (const AxisTick &tick : parts.power == PowerScale::Ends
                 ? ends
                 : powerTicks(scene.powerMin, scene.powerMax, powerCount)) {
            const float y = static_cast<float>(tick.fraction) * scene.heightScale;
            painter.setPen(axisPen);
            drawLine(painter, projector, {powerX, y, frequencyEdgeZ},
                     {powerX + powerOutward / 3, y, frequencyEdgeZ});
            if (projector.project({powerX + powerOutward * 1.6f, y, frequencyEdgeZ}, pixel))
                drawLabel(painter, pixel, tick.text);
        }
    }

    if (scene.hasMarker && projector.project(scene.marker, pixel)) {
        painter.setPen(QPen(Qt::black, 3.0));
        painter.drawEllipse(pixel, 5, 5);
        painter.setPen(QPen(Qt::white, 1.5));
        painter.drawEllipse(pixel, 5, 5);
    }
}

Spectrum3DOverlay::Spectrum3DOverlay(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
}

void Spectrum3DOverlay::setScenes(const std::vector<SpectrumAxesScene> &newScenes,
                                  const std::vector<QMatrix4x4> &newModels)
{
    scenes = newScenes;
    models = newModels;
    update();
}

void Spectrum3DOverlay::setCamera(const QMatrix4x4 &newViewProjection, QVector3D newEye)
{
    viewProjection = newViewProjection;
    eye = newEye;
    update();
}

namespace {

// A point's pixel, or false if it is behind the camera.
bool projectToPixel(const QMatrix4x4 &viewProjection, QSizeF size, QVector3D point, QPointF &pixel)
{
    const QVector4D clip = viewProjection * QVector4D(point, 1.0f);
    if (clip.w() <= 1e-6f)
        return false;
    pixel = QPointF((clip.x() / clip.w() + 1.0) / 2.0 * size.width(), (1.0 - clip.y() / clip.w()) / 2.0 * size.height());
    return true;
}

void paintAnnotationBox(QPainter &painter, QSizeF size, const QMatrix4x4 &viewProjection, AnnotationStyle style,
                        float heightScale, const SceneAnnotation &annotation)
{
    const QColor colour = annotation.box.color;
    if (style == AnnotationStyle::Outlines) {
        const std::vector<QVector3D> &points = annotation.outline;
        if (points.size() < 4)
            return;
        // Points about 3 px apart on screen: a whole recording's boxes are small, and projecting every point of each
        // costs more than drawing it.
        const size_t quarter = points.size() / 4;
        QPointF corners[4];
        for (int corner = 0; corner < 4; ++corner)
            if (!projectToPixel(viewProjection, size, points[corner * quarter], corners[corner]))
                return;
        double perimeter = 0.0;
        for (int corner = 0; corner < 4; ++corner) {
            const QPointF side = corners[(corner + 1) % 4] - corners[corner];
            perimeter += std::hypot(side.x(), side.y());
        }
        const size_t stride = std::max<size_t>(
            1, std::min<size_t>(quarter, static_cast<size_t>(3.0 * points.size() / std::max(1.0, perimeter))));
        QPolygonF outline;
        for (int edge = 0; edge < 4; ++edge) {
            const size_t end = edge == 3 ? points.size() : (edge + 1) * quarter;
            for (size_t at = edge * quarter; at < end; at += stride) {
                QPointF pixel;
                if (!projectToPixel(viewProjection, size, points[at], pixel))
                    return;
                outline << pixel;
            }
        }
        // An antialiased translucent fill costs as much as everything else together when boxes crowd.
        QColor fill = colour;
        fill.setAlpha(40);
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawPolygon(outline);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(colour, 1.0));
        painter.drawPolygon(outline);
        return;
    }
    const std::array<QVector3D, 8> corners = cageCorners(annotation.box, heightScale);
    std::array<QPointF, 8> pixels;
    for (int corner = 0; corner < 8; ++corner)
        if (!projectToPixel(viewProjection, size, corners[corner], pixels[corner]))
            return;
    QColor faint = colour;
    faint.setAlpha(150);
    // Antialiased lines wider than 1 px take Qt's much slower stroker.
    painter.setPen(QPen(faint, 1.0));
    QLineF lines[12];
    for (int corner = 0; corner < 4; ++corner) {
        const int next = (corner + 1) % 4;
        lines[corner * 3] = QLineF(pixels[corner], pixels[next]);
        lines[corner * 3 + 1] = QLineF(pixels[corner + 4], pixels[next + 4]);
        lines[corner * 3 + 2] = QLineF(pixels[corner], pixels[corner + 4]);
    }
    painter.drawLines(lines, 12);
}

struct PlacedLabel
{
    QString text;
    QColor colour;
    QPointF foot;
};

} // namespace

void paintSpectrumAnnotations(QPainter &painter, QSizeF size, const QMatrix4x4 &viewProjection, QVector3D eye,
                              const std::vector<SpectrumAxesScene> &scenes, const std::vector<QMatrix4x4> &models,
                              QHash<QString, ElidedLabel> &labelCache)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const QFontMetrics metrics = painter.fontMetrics();
    std::vector<LabelCandidate> candidates;
    std::vector<PlacedLabel> labels;
    for (size_t index = 0; index < scenes.size() && index < models.size(); ++index) {
        const SpectrumAxesScene &scene = scenes[index];
        if (!scene.valid || scene.annotationStyle == AnnotationStyle::Off)
            continue;
        const QMatrix4x4 surfaceProjection = viewProjection * models[index];
        for (const SceneAnnotation &annotation : scene.annotations) {
            paintAnnotationBox(painter, size, surfaceProjection, scene.annotationStyle, scene.heightScale, annotation);
            if (annotation.box.label.isEmpty())
                continue;
            const QVector3D anchor((annotation.box.x0 + annotation.box.x1) / 2, scene.labelHeight,
                                   (annotation.box.z0 + annotation.box.z1) / 2);
            QPointF anchorPixel;
            QPointF footPixel;
            if (!projectToPixel(surfaceProjection, size, anchor, anchorPixel)
                || !projectToPixel(surfaceProjection, size, annotation.labelFoot, footPixel))
                continue;
            auto cached = labelCache.find(annotation.box.label);
            if (cached == labelCache.end()) {
                // Labels come from files, so keep the cache bounded.
                if (labelCache.size() > 8192)
                    labelCache.clear();
                ElidedLabel elided;
                QStringList lines;
                for (const QString &line : annotationLabelLines(annotation.box.label)) {
                    lines.push_back(metrics.elidedText(line, Qt::ElideRight, annotationLabelMaximumWidth));
                    elided.width = std::max(elided.width, metrics.horizontalAdvance(lines.back()));
                }
                elided.text = lines.join(QLatin1Char('\n'));
                elided.lines = std::max(1, static_cast<int>(lines.size()));
                cached = labelCache.insert(annotation.box.label, elided);
            }
            const QString text = cached->text;
            const double width = cached->width + 10;
            const double height = cached->lines * metrics.height() + 4;
            double top = anchorPixel.y() - height;
            QPointF ceilingPixel;
            // The gap under a stacked layer is often shorter than a pill: hang it from the layer above.
            if (scene.labelCeiling > 0.0f
                && projectToPixel(surfaceProjection, size, QVector3D(anchor.x(), scene.labelCeiling, anchor.z()),
                                  ceilingPixel))
                top = std::max(top, ceilingPixel.y());
            candidates.push_back({QRectF(anchorPixel.x() - width / 2, top, width, height),
                                  (models[index].map(anchor) - eye).length()});
            labels.push_back({text, annotation.box.color, footPixel});
        }
    }
    const std::vector<int> kept = placeLabels(candidates);
    // Farthest first, so a nearer label's leader line passes over a farther one.
    for (auto index = kept.rbegin(); index != kept.rend(); ++index) {
        const QRectF &rect = candidates[static_cast<size_t>(*index)].rect;
        const PlacedLabel &label = labels[static_cast<size_t>(*index)];
        QColor leader = label.colour;
        leader.setAlpha(170);
        painter.setPen(QPen(leader, 1.0));
        painter.drawLine(label.foot, QPointF(rect.center().x(), rect.bottom()));
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(15, 16, 20, 200));
        painter.drawRoundedRect(rect, 4, 4);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(label.colour.lighter(130));
        painter.drawText(rect, Qt::AlignCenter, label.text);
    }
    painter.restore();
}

void Spectrum3DOverlay::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    for (size_t index = 0; index < scenes.size() && index < models.size(); ++index) {
        const QMatrix4x4 toSurface = models[index].inverted();
        // The side is judged in the scene, not in a narrow surface's own space, or a shared axis lands on an inner edge.
        painter.save();
        paintSpectrumAxes(painter, size(), viewProjection * models[index], toSurface.map(eye), scenes[index],
                          eye.x() < 0.5f);
        painter.restore();
    }
    paintSpectrumAnnotations(painter, size(), viewProjection, eye, scenes, models, labelCache);
}

void Spectrum3DOverlay::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::FontChange)
        labelCache.clear();
    QWidget::changeEvent(event);
}
