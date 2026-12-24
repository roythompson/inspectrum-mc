/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QPoint>
#include <QRhiWidget>
#include <memory>
#include <vector>

#include "spectrum3doverlay.h"
#include "spectrumcamera.h"
#include "spectrumlayout.h"
#include "spectrumsurfacerenderer.h"

// Drag to orbit, Shift+drag or right-drag to pan, wheel to zoom, double-click to reset.
// Draws one surface per channel shown, placed by the layout.
class Spectrum3DView : public QRhiWidget
{
    Q_OBJECT

public:
    explicit Spectrum3DView(QWidget *parent = nullptr);

    // Switching into or out of Stacked moves the camera to that layout's starting view.
    void setLayout(SpectrumLayout layout);
    void setSurfaceCount(int count);
    void setGrid(int surface, int rows, int columns, const std::vector<float> &dB);
    // New heights for the grid already shown, keeping the hover.
    void setCells(int surface, const std::vector<float> &dB);
    void setColormap(int surface, const std::array<QRgb, 256> &colormap);
    void setChannelLabel(int surface, const QString &label);
    void setAxes(int surface, const SpectrumGridAxes &axes, bool signedFrequency);
    void setPowerRange(int powerMin, int powerMax);
    void setHeightScale(float heightScale);
    void resetCamera();
    // Each surface's annotation boxes, draped on its heights or drawn as cages.
    void setAnnotations(int surface, const std::vector<AnnotationBox> &boxes);
    void setAnnotationStyle(AnnotationStyle style);
    // Marks a cell without reporting it as hovered, for a point hovered elsewhere.
    void setMarkerCell(bool visible, int surface, int row, int column);

    SpectrumLayout layout() const { return currentLayout; }
    int surfaceCount() const { return static_cast<int>(surfaces.size()); }
    const SurfacePlacement &placement(int surface) const { return placements[static_cast<size_t>(surface)]; }
    const std::vector<float> &cells(int surface) const { return surfaces[static_cast<size_t>(surface)].dB; }
    const SpectrumCamera &currentCamera() const { return camera; }
    const SpectrumAxesScene &axesScene(int surface = 0) const { return scenes[static_cast<size_t>(surface)]; }

signals:
    // The cell under the pointer; valid is false when the pointer is off every surface.
    void hoverChanged(bool valid, int surface, int row, int column);
    // Alt+wheel over the surface: steps through time, positive for later.
    void timeScrolled(double steps);

protected:
    void initialize(QRhiCommandBuffer *commandBuffer) override;
    void render(QRhiCommandBuffer *commandBuffer) override;
    void releaseResources() override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    struct Surface
    {
        int rows = 0;
        int columns = 0;
        std::vector<float> dB;
        std::vector<AnnotationBox> boxes;
        std::unique_ptr<SpectrumSurfaceRenderer> renderer;
        bool initialized = false;
    };

    std::vector<Surface> surfaces;
    std::vector<SurfacePlacement> placements;
    std::vector<OverlayBand> overlayBands;
    // One per surface; the shared fields (axes, power, height) are kept the same in all.
    std::vector<SpectrumAxesScene> scenes;
    SpectrumLayout currentLayout = SpectrumLayout::Single;
    AnnotationStyle annotationStyle = AnnotationStyle::Off;
    SpectrumCamera camera;
    Spectrum3DOverlay *overlay;
    float heightScale = 0.3f;
    int powerMin = -100;
    int powerMax = 0;
    QPoint lastPointer;
    bool hovering = false;

    // Single draws only the first surface.
    int shownCount() const;
    float aspect() const;
    void cameraChanged();
    void updatePlacements();
    void updateOverlay();
    SpectrumHeightField heightField(int surface) const;
    // The scene's annotations from the surface's boxes, its heights and the style.
    void updateAnnotationGeometry(int surface);
    void updateEveryAnnotationGeometry();
    void updateHover(QPointF pixel);
    void clearHover();
};
