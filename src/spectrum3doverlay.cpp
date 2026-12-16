/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrum3doverlay.h"

#include <QPainter>
#include <algorithm>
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

void Spectrum3DOverlay::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    for (size_t index = 0; index < scenes.size() && index < models.size(); ++index) {
        const QMatrix4x4 toSurface = models[index].inverted();
        // The side is judged in the scene, not in a narrow surface's own space, or a shared axis lands on an inner edge.
        paintSpectrumAxes(painter, size(), viewProjection * models[index], toSurface.map(eye), scenes[index],
                          eye.x() < 0.5f);
    }
}
