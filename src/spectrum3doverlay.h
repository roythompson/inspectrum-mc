/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QHash>
#include <QMatrix4x4>
#include <QVector3D>
#include <QWidget>
#include <vector>

#include "spectrum3daxes.h"
#include <QVector>
#include "spectrumannotations.h"
#include "spectrumlayout.h"

class QPainter;

// An annotation's box as one surface draws it, in that surface's own space.
struct SceneAnnotation
{
    AnnotationBox box;
    std::vector<QVector3D> outline;  // draped on the surface; used by Outlines
    QVector3D labelFoot;             // where the label's leader line meets the box
};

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
    // Camera, marker and sibling-surface updates share the same immutable outlines.
    QVector<SceneAnnotation> annotations;
    AnnotationStyle annotationStyle = AnnotationStyle::Off;
    float labelHeight = 0.4f;
    // Labels keep below this height in the surface's own space; 0 for none.
    float labelCeiling = 0.0f;
};

// Frequency along the near front edge, time along the near side edge, and a dB
// scale standing at the far end of the frequency axis, all projected from 3D.
void paintSpectrumAxes(QPainter &painter, QSizeF size, const QMatrix4x4 &viewProjection,
                       QVector3D eye, const SpectrumAxesScene &scene);
// eyeOnLeft: which side of the whole scene the camera is on, for the time and power axes.
void paintSpectrumAxes(QPainter &painter, QSizeF size, const QMatrix4x4 &viewProjection,
                       QVector3D eye, const SpectrumAxesScene &scene, bool eyeOnLeft);

// A label as drawn: its text elided to the maximum width, and that text's width in pixels.
struct ElidedLabel
{
    QString text;
    int width = 0;
    int lines = 1;
};

// Every surface's annotation boxes, then their labels, placed across all surfaces nearest first.
// labelCache keeps each label's elided text between paints, for the painter's font.
void paintSpectrumAnnotations(QPainter &painter, QSizeF size, const QMatrix4x4 &viewProjection, QVector3D eye,
                              const std::vector<SpectrumAxesScene> &scenes, const std::vector<QMatrix4x4> &models,
                              QHash<QString, ElidedLabel> &labelCache);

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
    void changeEvent(QEvent *event) override;

private:
    std::vector<SpectrumAxesScene> scenes;
    std::vector<QMatrix4x4> models;
    QMatrix4x4 viewProjection;
    QVector3D eye;
    QHash<QString, ElidedLabel> labelCache;
};
