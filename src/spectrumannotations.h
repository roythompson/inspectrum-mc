/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QColor>
#include <QHash>
#include <QRectF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector3D>
#include <array>
#include <vector>

#include "samplesource.h"
#include "spectrum3daxes.h"
#include "spectrumgrid.h"
#include "spectrumlayout.h"

enum class AnnotationStyle { Off, Outlines, Cages };

// An annotation's box on one surface: x is frequency and z time over [0, 1], clipped to the surface.
struct AnnotationBox
{
    float x0 = 0.0f;
    float x1 = 0.0f;
    float z0 = 0.0f;
    float z1 = 0.0f;
    QColor color;
    QString label;
    QString comment;
    QString transmitter;  // empty when the annotation names none
    int index = -1;  // into the channel's annotation list
};

enum class AnnotationColors { File, Transmitter };

// Boxes without a transmitter while colouring by transmitter.
const QColor noTransmitterColor(110, 110, 110);

// The 2D spectrogram draws the other events as state lanes, full-height markers or not at all.
bool isDrawnAsBox(const Annotation &annotation);

// The file's own colour when it has a valid one, otherwise the colour the 2D spectrogram uses.
QColor annotationColor(const Annotation &annotation);

// The file's <namespace>:tx_id, else the label's "TX <id>" field; empty if neither.
QString annotationTransmitter(const Annotation &annotation);

// A distinct colour per transmitter across every channel, given out in order of first appearance, so colours stay
// put as the window moves.
QHash<QString, QColor> transmitterColors(const std::vector<const std::vector<Annotation> *> &channels);

// Each box in its transmitter's colour, or noTransmitterColor if it names none.
void colorByTransmitter(std::vector<AnnotationBox> &boxes, const QHash<QString, QColor> &colors);

// The boxes the 2D spectrogram draws for these annotations, placed on the grid's surface.
std::vector<AnnotationBox> annotationBoxes(const std::vector<Annotation> &annotations, bool filterOn,
                                           const QSet<int> &visibleIndices, const SpectrumGrid &grid);

// How far an outline sits above the surface, so it isn't buried in it.
constexpr float annotationLift = 0.004f;

// The box's edges on the surface, lifted, with the height smoothed along the outline.
std::vector<QVector3D> drapedOutline(const AnnotationBox &box, const SpectrumHeightField &field);

// The four bottom corners at height 0, then the four top corners at the Height, each in order around the box.
std::array<QVector3D, 8> cageCorners(const AnnotationBox &box, float heightScale);

// The box under a cell's centre, the smallest where boxes overlap; -1 if none.
int annotationBoxAt(const std::vector<AnnotationBox> &boxes, int rows, int columns, int row, int column);

// The height labels float at, in a surface's own space.
float annotationLabelHeight(SpectrumLayout layout, int surfaces, float heightScale);

// In a stacked layer's own space, the floor of the layer above it; 0 when nothing is above.
float annotationLabelCeiling(SpectrumLayout layout, int surfaces, int index, float heightScale);

struct LabelCandidate
{
    QRectF rect;
    float distance;  // from the camera
};

// Which candidates to draw: nearest first, each kept unless it overlaps one already kept.
std::vector<int> placeLabels(const std::vector<LabelCandidate> &candidates);

// A label's lines: one per " | "-separated field, so fields at the end aren't cut off.
QStringList annotationLabelLines(const QString &label);

// Labels are elided to this width in pixels.
constexpr int annotationLabelMaximumWidth = 260;
