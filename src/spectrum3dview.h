/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QPoint>
#include <QRhiWidget>
#include <vector>

#include "spectrum3doverlay.h"
#include "spectrumcamera.h"
#include "spectrumsurfacerenderer.h"

// Drag to orbit, Shift+drag or right-drag to pan, wheel to zoom, double-click to reset.
class Spectrum3DView : public QRhiWidget
{
    Q_OBJECT

public:
    explicit Spectrum3DView(QWidget *parent = nullptr);

    void setGrid(int rows, int columns, const std::vector<float> &dB);
    // New heights for the grid already shown, keeping the hover.
    void setCells(const std::vector<float> &dB);
    void setAxes(const SpectrumGridAxes &axes, bool signedFrequency);
    void setPowerRange(int powerMin, int powerMax);
    void setColormap(const std::array<QRgb, 256> &colormap);
    void setHeightScale(float heightScale);
    void resetCamera();
    void setChannelLabel(const QString &label);
    // Marks a cell without reporting it as hovered, for a point hovered elsewhere.
    void setMarkerCell(bool visible, int row, int column);
    const SpectrumAxesScene &axesScene() const { return scene; }

signals:
    // The cell under the pointer; valid is false when the pointer is off the surface.
    void hoverChanged(bool valid, int row, int column);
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
    SpectrumSurfaceRenderer renderer;
    SpectrumCamera camera;
    Spectrum3DOverlay *overlay;
    SpectrumAxesScene scene;
    int rows = 0;
    int columns = 0;
    std::vector<float> dB;
    QPoint lastPointer;
    bool hovering = false;

    float aspect() const;
    void cameraChanged();
    void updateHover(QPointF pixel);
    void clearHover();
};
