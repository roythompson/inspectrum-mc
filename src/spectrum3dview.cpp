/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrum3dview.h"

#include <QMouseEvent>
#include <QWheelEvent>

Spectrum3DView::Spectrum3DView(QWidget *parent) : QRhiWidget(parent)
{
    setMinimumSize(320, 240);
    setFocusPolicy(Qt::ClickFocus);
    setMouseTracking(true);
    overlay = new Spectrum3DOverlay(this);
    cameraChanged();
}

void Spectrum3DView::setGrid(int newRows, int newColumns, const std::vector<float> &newDb)
{
    rows = newRows;
    columns = newColumns;
    dB = newDb;
    renderer.setGrid(rows, columns, dB);
    clearHover();
    update();
}

void Spectrum3DView::setCells(const std::vector<float> &newDb)
{
    dB = newDb;
    renderer.setGrid(rows, columns, dB);
    if (scene.hasMarker) {
        const SpectrumHeightField field{rows, columns, dB.data(), scene.powerMin, scene.powerMax,
                                        scene.heightScale};
        scene.marker.setY(field.heightAt(scene.marker.x(), scene.marker.z()));
        overlay->setScene(scene);
    }
    update();
}

void Spectrum3DView::setAxes(const SpectrumGridAxes &axes, bool signedFrequency)
{
    scene.valid = axes.rows > 0;
    scene.axes = axes;
    scene.signedFrequency = signedFrequency;
    overlay->setScene(scene);
}

void Spectrum3DView::setPowerRange(int powerMin, int powerMax)
{
    renderer.setPowerRange(powerMin, powerMax);
    scene.powerMin = powerMin;
    scene.powerMax = powerMax;
    overlay->setScene(scene);
    update();
}

void Spectrum3DView::setColormap(const std::array<QRgb, 256> &colormap)
{
    renderer.setColormap(colormap);
    update();
}

void Spectrum3DView::setHeightScale(float heightScale)
{
    renderer.setHeightScale(heightScale);
    scene.heightScale = heightScale;
    overlay->setScene(scene);
    update();
}

void Spectrum3DView::resetCamera()
{
    camera.reset();
    cameraChanged();
}

void Spectrum3DView::initialize(QRhiCommandBuffer *)
{
    renderer.initialize(rhi(), renderTarget()->renderPassDescriptor(), sampleCount());
    setToolTip(tr("Rendering with %1").arg(QString::fromLatin1(rhi()->backendName())));
}

void Spectrum3DView::render(QRhiCommandBuffer *commandBuffer)
{
    renderer.render(commandBuffer, renderTarget(),
                    rhi()->clipSpaceCorrMatrix() * camera.viewProjection(aspect()),
                    palette().color(QPalette::Window).darker(160));
}

void Spectrum3DView::releaseResources()
{
    renderer.releaseResources();
}

void Spectrum3DView::resizeEvent(QResizeEvent *event)
{
    QRhiWidget::resizeEvent(event);
    overlay->setGeometry(rect());
    cameraChanged();
}

void Spectrum3DView::mousePressEvent(QMouseEvent *event)
{
    lastPointer = event->position().toPoint();
}

void Spectrum3DView::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint pointer = event->position().toPoint();
    const QPoint delta = pointer - lastPointer;
    lastPointer = pointer;
    const bool panning = (event->buttons() & Qt::RightButton)
        || ((event->buttons() & Qt::LeftButton) && (event->modifiers() & Qt::ShiftModifier));
    if (panning)
        camera.pan(delta.x(), delta.y(), height());
    else if (event->buttons() & Qt::LeftButton)
        camera.orbit(delta.x(), delta.y());
    else {
        updateHover(event->position());
        return;
    }
    cameraChanged();
    updateHover(event->position());
}

void Spectrum3DView::mouseDoubleClickEvent(QMouseEvent *)
{
    resetCamera();
}

void Spectrum3DView::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::AltModifier) {
        // Some platforms turn an Alt+wheel into a sideways scroll.
        const QPoint delta = event->angleDelta();
        emit timeScrolled(-(delta.y() != 0 ? delta.y() : delta.x()) / 120.0);
        event->accept();
        return;
    }
    camera.zoom(event->angleDelta().y() / 120.0f);
    cameraChanged();
    updateHover(event->position());
    event->accept();
}

void Spectrum3DView::leaveEvent(QEvent *event)
{
    QRhiWidget::leaveEvent(event);
    clearHover();
}

float Spectrum3DView::aspect() const
{
    return height() > 0 ? float(width()) / height() : 1.0f;
}

void Spectrum3DView::cameraChanged()
{
    overlay->setCamera(camera.viewProjection(aspect()), camera.eye());
    update();
}

void Spectrum3DView::updateHover(QPointF pixel)
{
    if (rows < 2 || columns < 2 || width() <= 0 || height() <= 0) {
        clearHover();
        return;
    }
    QVector3D origin;
    QVector3D direction;
    rayThroughPixel(camera.viewProjection(aspect()), size(), pixel, origin, direction);
    const SpectrumHeightField field{rows, columns, dB.data(), scene.powerMin, scene.powerMax,
                                    scene.heightScale};
    int row = 0;
    int column = 0;
    if (!pickSurfaceCell(field, origin, direction, row, column)) {
        clearHover();
        return;
    }
    setMarkerCell(true, row, column);
    hovering = true;
    emit hoverChanged(true, row, column);
}

void Spectrum3DView::setMarkerCell(bool visible, int row, int column)
{
    scene.hasMarker = visible && row >= 0 && row < rows && column >= 0 && column < columns
        && rows >= 2 && columns >= 2;
    if (scene.hasMarker) {
        const SpectrumHeightField field{rows, columns, dB.data(), scene.powerMin, scene.powerMax,
                                        scene.heightScale};
        const float x = (column + 0.5f) / columns;
        const float z = (row + 0.5f) / rows;
        scene.marker = QVector3D(x, field.heightAt(x, z), z);
    }
    overlay->setScene(scene);
}

void Spectrum3DView::clearHover()
{
    scene.hasMarker = false;
    overlay->setScene(scene);
    if (hovering) {
        hovering = false;
        emit hoverChanged(false, 0, 0);
    }
}

void Spectrum3DView::setChannelLabel(const QString &label)
{
    scene.channelLabel = label;
    overlay->setScene(scene);
}
