/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QMatrix4x4>
#include <QVector3D>
#include <QWidget>
#include <vector>

#include "spectrum3daxes.h"
#include "spectrumlayout.h"

class QPainter;

struct SpectrumAxesScene
{
    bool valid = false;
    SpectrumGridAxes axes;
    bool signedFrequency = false;
    QString channelLabel;
    int powerMin = -100;
    int powerMax = 0;
    float heightScale = 0.3f;
    bool hasMarker = false;
    QVector3D marker;
    SpectrumAxesParts parts;
};

// Frequency along the near front edge, time along the near side edge, and a dB
// scale standing at the far end of the frequency axis, all projected from 3D.
void paintSpectrumAxes(QPainter &painter, QSizeF size, const QMatrix4x4 &viewProjection,
                       QVector3D eye, const SpectrumAxesScene &scene);
// eyeOnLeft: which side of the whole scene the camera is on, for the time and power axes.
void paintSpectrumAxes(QPainter &painter, QSizeF size, const QMatrix4x4 &viewProjection,
                       QVector3D eye, const SpectrumAxesScene &scene, bool eyeOnLeft);

// Transparent to the mouse, so the view under it still orbits and hovers.
class Spectrum3DOverlay : public QWidget
{
public:
    explicit Spectrum3DOverlay(QWidget *parent);
    // One scene per surface, each drawn through its surface's model matrix.
    void setScenes(const std::vector<SpectrumAxesScene> &scenes, const std::vector<QMatrix4x4> &models);
    void setCamera(const QMatrix4x4 &viewProjection, QVector3D eye);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    std::vector<SpectrumAxesScene> scenes;
    std::vector<QMatrix4x4> models;
    QMatrix4x4 viewProjection;
    QVector3D eye;
};
