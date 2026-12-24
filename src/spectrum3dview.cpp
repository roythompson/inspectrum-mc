/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrum3dview.h"

#include <QDebug>
#include <QMouseEvent>
#include <QWheelEvent>

Spectrum3DView::Spectrum3DView(QWidget *parent) : QRhiWidget(parent)
{
    setMinimumSize(320, 240);
    setFocusPolicy(Qt::ClickFocus);
    setMouseTracking(true);
    overlay = new Spectrum3DOverlay(this);
    setSurfaceCount(1);
    cameraChanged();
}

void Spectrum3DView::setLayout(SpectrumLayout layout)
{
    if (layout == currentLayout)
        return;
    const bool stackedChanged = (layout == SpectrumLayout::Stacked) != (currentLayout == SpectrumLayout::Stacked);
    currentLayout = layout;
    updatePlacements();
    if (stackedChanged)
        resetCamera();
    clearHover();
    update();
}

void Spectrum3DView::setSurfaceCount(int count)
{
    count = std::max(1, count);
    if (count == surfaceCount())
        return;
    surfaces.resize(static_cast<size_t>(count));
    scenes.resize(static_cast<size_t>(count));
    for (Surface &surface : surfaces) {
        if (!surface.renderer) {
            surface.renderer = std::make_unique<SpectrumSurfaceRenderer>();
            surface.renderer->setPowerRange(powerMin, powerMax);
            surface.renderer->setHeightScale(heightScale);
        }
    }
    for (SpectrumAxesScene &scene : scenes) {
        scene.powerMin = powerMin;
        scene.powerMax = powerMax;
        scene.heightScale = heightScale;
    }
    const bool stacked = currentLayout == SpectrumLayout::Stacked;
    updatePlacements();
    if (stacked)
        resetCamera();
    clearHover();
    update();
}

void Spectrum3DView::setGrid(int surface, int newRows, int newColumns, const std::vector<float> &newDb)
{
    if (surface < 0 || surface >= surfaceCount())
        return;
    Surface &target = surfaces[static_cast<size_t>(surface)];
    target.rows = newRows;
    target.columns = newColumns;
    target.dB = newDb;
    target.renderer->setGrid(newRows, newColumns, target.dB);
    updateAnnotationGeometry(surface);
    updateOverlay();
    clearHover();
    update();
}

void Spectrum3DView::setCells(int surface, const std::vector<float> &newDb)
{
    if (surface < 0 || surface >= surfaceCount())
        return;
    Surface &target = surfaces[static_cast<size_t>(surface)];
    target.dB = newDb;
    target.renderer->setGrid(target.rows, target.columns, target.dB);
    SpectrumAxesScene &scene = scenes[static_cast<size_t>(surface)];
    if (scene.hasMarker)
        scene.marker.setY(heightField(surface).heightAt(scene.marker.x(), scene.marker.z()));
    updateAnnotationGeometry(surface);
    updateOverlay();
    update();
}

void Spectrum3DView::setColormap(int surface, const std::array<QRgb, 256> &colormap)
{
    if (surface < 0 || surface >= surfaceCount())
        return;
    surfaces[static_cast<size_t>(surface)].renderer->setColormap(colormap);
    update();
}

void Spectrum3DView::setChannelLabel(int surface, const QString &label)
{
    if (surface < 0 || surface >= surfaceCount())
        return;
    scenes[static_cast<size_t>(surface)].channelLabel = label;
    updateOverlay();
}

void Spectrum3DView::setAxes(int surface, const SpectrumGridAxes &axes, bool signedFrequency)
{
    if (surface < 0 || surface >= surfaceCount())
        return;
    SpectrumAxesScene &scene = scenes[static_cast<size_t>(surface)];
    const bool bandChanged = scene.axes.lowHz != axes.lowHz || scene.axes.highHz != axes.highHz;
    scene.valid = axes.rows > 0;
    scene.axes = axes;
    scene.signedFrequency = signedFrequency;
    if (bandChanged && currentLayout == SpectrumLayout::Overlay) {
        updatePlacements();
        update();
        return;
    }
    updateOverlay();
}

void Spectrum3DView::setPowerRange(int newPowerMin, int newPowerMax)
{
    powerMin = newPowerMin;
    powerMax = newPowerMax;
    for (Surface &surface : surfaces)
        surface.renderer->setPowerRange(powerMin, powerMax);
    for (SpectrumAxesScene &scene : scenes) {
        scene.powerMin = powerMin;
        scene.powerMax = powerMax;
    }
    updateEveryAnnotationGeometry();
    updateOverlay();
    update();
}

void Spectrum3DView::setHeightScale(float newHeightScale)
{
    heightScale = newHeightScale;
    for (Surface &surface : surfaces)
        surface.renderer->setHeightScale(heightScale);
    for (SpectrumAxesScene &scene : scenes)
        scene.heightScale = heightScale;
    updateEveryAnnotationGeometry();
    updatePlacements();
    if (currentLayout == SpectrumLayout::Stacked)
        resetCamera();
    update();
}

void Spectrum3DView::resetCamera()
{
    if (currentLayout == SpectrumLayout::Stacked && surfaceCount() > 1)
        camera = stackedCamera(surfaceCount(), heightScale, aspect());
    else
        camera.reset();
    cameraChanged();
}

void Spectrum3DView::initialize(QRhiCommandBuffer *)
{
    for (Surface &surface : surfaces)
        surface.initialized = false;
}

void Spectrum3DView::render(QRhiCommandBuffer *commandBuffer)
{
    QRhiResourceUpdateBatch *updates = rhi()->nextResourceUpdateBatch();
    const QMatrix4x4 viewProjection = rhi()->clipSpaceCorrMatrix() * camera.viewProjection(aspect());
    for (size_t index = 0; index < surfaces.size(); ++index) {
        Surface &surface = surfaces[index];
        if (!surface.initialized) {
            surface.renderer->initialize(rhi(), renderTarget()->renderPassDescriptor(), sampleCount());
            surface.initialized = true;
        }
        surface.renderer->prepare(updates, viewProjection * placements[index].model);
    }
    commandBuffer->beginPass(renderTarget(), palette().color(QPalette::Window).darker(160), {1.0f, 0},
                             updates);
    for (int index = 0; index < shownCount(); ++index)
        surfaces[static_cast<size_t>(index)].renderer->draw(commandBuffer, renderTarget()->pixelSize());
    commandBuffer->endPass();
}

void Spectrum3DView::releaseResources()
{
    for (Surface &surface : surfaces) {
        surface.renderer->releaseResources();
        surface.initialized = false;
    }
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

int Spectrum3DView::shownCount() const
{
    return currentLayout == SpectrumLayout::Single ? 1 : surfaceCount();
}

float Spectrum3DView::aspect() const
{
    return height() > 0 ? float(width()) / height() : 1.0f;
}

void Spectrum3DView::cameraChanged()
{
    overlay->setCamera(camera.viewProjection(aspect()), camera.eye());
    // Which surface carries the shared time axis depends on the side the camera is on.
    updateOverlay();
    update();
}

void Spectrum3DView::updatePlacements()
{
    placements = surfacePlacements(currentLayout, surfaceCount(), heightScale);
    // Single places one surface; the rest still need a placement for prepare(), though they aren't drawn.
    placements.resize(surfaces.size(), SurfacePlacement());
    overlayBands.clear();
    if (currentLayout == SpectrumLayout::Overlay && surfaceCount() > 1) {
        std::vector<FrequencyRange> ranges;
        for (const auto &scene : scenes)
            ranges.push_back({scene.axes.lowHz, scene.axes.highHz});
        overlayBands = placeOverlay(ranges, heightScale, placements);
    }
    updateOverlay();
}

void Spectrum3DView::setAnnotations(int surface, const std::vector<AnnotationBox> &boxes)
{
    if (surface < 0 || surface >= surfaceCount())
        return;
    surfaces[static_cast<size_t>(surface)].boxes = boxes;
    updateAnnotationGeometry(surface);
    updateOverlay();
}

void Spectrum3DView::setAnnotationStyle(AnnotationStyle style)
{
    annotationStyle = style;
    updateEveryAnnotationGeometry();
    updateOverlay();
}

void Spectrum3DView::updateAnnotationGeometry(int surface)
{
    const Surface &source = surfaces[static_cast<size_t>(surface)];
    SpectrumAxesScene &scene = scenes[static_cast<size_t>(surface)];
    scene.annotations = QVector<SceneAnnotation>();
    // heightAt needs two rows and two columns to interpolate between.
    const bool hasHeights = source.rows >= 2 && source.columns >= 2
        && source.dB.size() == static_cast<size_t>(source.rows) * source.columns;
    if (annotationStyle == AnnotationStyle::Off || !hasHeights)
        return;
    const SpectrumHeightField field = heightField(surface);
    scene.annotations.reserve(static_cast<int>(source.boxes.size()));
    for (const AnnotationBox &box : source.boxes) {
        SceneAnnotation annotation;
        annotation.box = box;
        const float x = (box.x0 + box.x1) / 2;
        const float z = (box.z0 + box.z1) / 2;
        if (annotationStyle == AnnotationStyle::Outlines) {
            annotation.outline = drapedOutline(box, field);
            annotation.labelFoot = QVector3D(x, field.heightAt(x, z) + annotationLift, z);
        } else {
            annotation.labelFoot = QVector3D(x, heightScale, z);
        }
        scene.annotations.push_back(std::move(annotation));
    }
}

void Spectrum3DView::updateEveryAnnotationGeometry()
{
    for (int surface = 0; surface < surfaceCount(); ++surface)
        updateAnnotationGeometry(surface);
}

void Spectrum3DView::updateOverlay()
{
    const bool eyeOnLeft = camera.eye().x() < 0.5f;
    const int shown = shownCount();
    std::vector<SpectrumAxesScene> shownScenes;
    std::vector<QMatrix4x4> models;
    for (int index = 0; index < shown && index < static_cast<int>(placements.size()); ++index) {
        scenes[static_cast<size_t>(index)].parts = axesPartsFor(currentLayout, index, shown, eyeOnLeft);
        scenes[static_cast<size_t>(index)].annotationStyle = annotationStyle;
        scenes[static_cast<size_t>(index)].labelHeight = annotationLabelHeight(currentLayout, shown, heightScale);
        scenes[static_cast<size_t>(index)].labelCeiling =
            annotationLabelCeiling(currentLayout, shown, index, heightScale);
        shownScenes.push_back(scenes[static_cast<size_t>(index)]);
        if (!overlayBands.empty())
            shownScenes.back().channelLabel.clear();
        models.push_back(placements[static_cast<size_t>(index)].model);
    }
    // Keep hover and annotation coordinates local to each channel. Draw the shared
    // axes separately so even partially overlapping channels have just one set of ticks.
    for (size_t i = 0; i < overlayBands.size(); ++i) {
        const auto &band = overlayBands[i];
        const auto &source = scenes[band.surfaces.front()];
        SpectrumAxesScene axis;
        axis.valid = source.valid;
        axis.axes = source.axes;
        axis.axes.lowHz = band.range.lowHz;
        axis.axes.highHz = band.range.highHz;
        axis.signedFrequency = source.signedFrequency;
        axis.powerMin = powerMin;
        axis.powerMax = powerMax;
        axis.heightScale = heightScale;
        axis.parts = axesPartsFor(SpectrumLayout::SideBySide, i, overlayBands.size(), eyeOnLeft);
        QStringList labels;
        for (size_t surface : band.surfaces)
            labels << scenes[surface].channelLabel;
        axis.channelLabel = labels.join(QStringLiteral(" / "));
        shownScenes.push_back(std::move(axis));
        models.push_back(band.model);
    }
    overlay->setScenes(shownScenes, models);
}

SpectrumHeightField Spectrum3DView::heightField(int surface) const
{
    const Surface &source = surfaces[static_cast<size_t>(surface)];
    return {source.rows, source.columns, source.dB.data(), powerMin, powerMax, heightScale};
}

void Spectrum3DView::updateHover(QPointF pixel)
{
    if (width() <= 0 || height() <= 0) {
        clearHover();
        return;
    }
    QVector3D origin;
    QVector3D direction;
    rayThroughPixel(camera.viewProjection(aspect()), size(), pixel, origin, direction);
    const int shown = shownCount();
    std::vector<PlacedHeightField> placed;
    for (int index = 0; index < shown; ++index)
        placed.push_back({heightField(index), placements[static_cast<size_t>(index)].model});
    int surface = 0;
    int row = 0;
    int column = 0;
    if (!pickAcrossSurfaces(placed, origin, direction, surface, row, column)) {
        clearHover();
        return;
    }
    setMarkerCell(true, surface, row, column);
    hovering = true;
    emit hoverChanged(true, surface, row, column);
}

void Spectrum3DView::setMarkerCell(bool visible, int surface, int row, int column)
{
    for (SpectrumAxesScene &scene : scenes)
        scene.hasMarker = false;
    if (visible && surface >= 0 && surface < surfaceCount()) {
        const Surface &target = surfaces[static_cast<size_t>(surface)];
        SpectrumAxesScene &scene = scenes[static_cast<size_t>(surface)];
        scene.hasMarker = row >= 0 && row < target.rows && column >= 0 && column < target.columns
            && target.rows >= 2 && target.columns >= 2;
        if (scene.hasMarker) {
            const float x = (column + 0.5f) / target.columns;
            const float z = (row + 0.5f) / target.rows;
            scene.marker = QVector3D(x, heightField(surface).heightAt(x, z), z);
        }
    }
    updateOverlay();
}

void Spectrum3DView::clearHover()
{
    for (SpectrumAxesScene &scene : scenes)
        scene.hasMarker = false;
    updateOverlay();
    if (hovering) {
        hovering = false;
        emit hoverChanged(false, 0, 0, 0);
    }
}
