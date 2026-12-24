/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "spectrumannotations.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

bool near(double a, double b, double tolerance = 1e-4)
{
    return std::abs(a - b) <= tolerance;
}

const double centreHz = 100e6;

// Ten rows of 100 samples from sample 1000 (1000 to 2000), two columns over -500 to +500 Hz.
SpectrumGrid tenByTwoGrid()
{
    SpectrumGrid grid;
    grid.rows = 10;
    grid.columns = 2;
    grid.dB.assign(20, -80.0f);
    grid.firstSample = 1000;
    grid.samplesPerRow = 100.0;
    grid.lowestOffsetHz = -500.0;
    grid.highestOffsetHz = 500.0;
    grid.complete = true;
    return grid;
}

Annotation annotation(size_t first, size_t last, double lowHz, double highHz, const QString &event = QString())
{
    return Annotation({first, last}, {lowHz, highHz}, QStringLiteral("label"), QStringLiteral("comment"), event,
                      centreHz);
}

void test_a_box_lands_where_the_axes_put_its_frequencies_and_times()
{
    const SpectrumGrid grid = tenByTwoGrid();
    // Edges at the centres of columns 0 and 1 and of rows 2 and 4.
    const std::vector<Annotation> annotations{annotation(1250, 1450, centreHz - 250, centreHz + 250)};

    const auto boxes = annotationBoxes(annotations, false, {}, grid);

    require(boxes.size() == 1, "the annotation got no box");
    require(near(boxes[0].x0, 0.5 / 2) && near(boxes[0].x1, 1.5 / 2) && near(boxes[0].z0, 2.5 / 10)
                && near(boxes[0].z1, 4.5 / 10),
            "the box was not at the centres of the cells holding its edges");
    const SpectrumGridAxes absolute = spectrumGridAxes(grid, 1000.0, centreHz);
    const SpectrumGridAxes relative = spectrumGridAxes(grid, 1000.0, 0.0);
    require(near(absolute.frequencyAtColumn(0), centreHz - 250) && near(absolute.frequencyAtColumn(1), centreHz + 250)
                && near(relative.frequencyAtColumn(0), -250) && near(absolute.timeAtRow(2) * 1000.0, 1250)
                && near(absolute.timeAtRow(4) * 1000.0, 1450),
            "the axes disagree with the box about those cells");
}

void test_a_box_is_clipped_to_the_surface()
{
    const std::vector<Annotation> annotations{annotation(500, 1500, centreHz - 2000, centreHz + 100)};

    const auto boxes = annotationBoxes(annotations, false, {}, tenByTwoGrid());

    require(boxes.size() == 1 && near(boxes[0].x0, 0) && near(boxes[0].x1, 0.6) && near(boxes[0].z0, 0)
                && near(boxes[0].z1, 0.5),
            "a box reaching past the surface was not clipped to it");
}

void test_annotations_outside_the_window_or_band_have_no_box()
{
    const std::vector<Annotation> annotations{
        annotation(2100, 2200, centreHz - 100, centreHz + 100),
        annotation(100, 200, centreHz - 100, centreHz + 100),
        annotation(1200, 1300, centreHz + 600, centreHz + 900),
    };

    const auto boxes = annotationBoxes(annotations, false, {}, tenByTwoGrid());

    require(boxes.empty(), "an annotation outside the window or band got a box");
}

void test_lanes_markers_and_tune_transitions_have_no_box()
{
    std::vector<Annotation> annotations;
    for (const char *event : {"tune_transition", "data_invalid", "calibration", "context", "state_event", "gap", ""})
        annotations.push_back(annotation(1200, 1300, centreHz - 100, centreHz + 100, QString::fromLatin1(event)));

    const auto boxes = annotationBoxes(annotations, false, {}, tenByTwoGrid());

    require(boxes.size() == 2 && boxes[0].index == 5 && boxes[1].index == 6,
            "the boxes were not exactly the gap and the plain annotation");
}

void test_the_timeline_filter_keeps_only_its_annotations()
{
    const std::vector<Annotation> annotations{
        annotation(1200, 1300, centreHz - 100, centreHz + 100),
        annotation(1400, 1500, centreHz - 100, centreHz + 100),
        annotation(1600, 1700, centreHz - 100, centreHz + 100),
    };

    const auto filtered = annotationBoxes(annotations, true, {1}, tenByTwoGrid());
    const auto unfiltered = annotationBoxes(annotations, false, {1}, tenByTwoGrid());

    require(filtered.size() == 1 && filtered[0].index == 1, "the filter did not keep only its annotation");
    require(unfiltered.size() == 3, "with the filter off, annotations were left out");
}

void test_a_box_carries_its_label_comment_and_colour()
{
    Annotation coloured = annotation(1200, 1300, centreHz - 100, centreHz + 100);
    coloured.label = QStringLiteral("802.11b #279");
    coloured.comment = QStringLiteral("Bad FCS");
    coloured.color = QStringLiteral("#d50000");

    const auto boxes = annotationBoxes({coloured}, false, {}, tenByTwoGrid());

    require(boxes.size() == 1 && boxes[0].label == "802.11b #279" && boxes[0].comment == "Bad FCS"
                && boxes[0].color == QColor("#d50000") && boxes[0].index == 0,
            "a box lost its annotation's label, comment, colour or index");
}

void test_the_colour_falls_back_to_the_spectrograms()
{
    Annotation own = annotation(0, 1, 0, 1);
    own.color = QStringLiteral("#00c853");
    Annotation invalid = annotation(0, 1, 0, 1);
    invalid.color = QStringLiteral("not a colour");
    const Annotation gap = annotation(0, 1, 0, 1, QStringLiteral("gap"));
    const Annotation plain = annotation(0, 1, 0, 1);

    require(annotationColor(own) == QColor("#00c853"), "the file's own colour was not used");
    require(annotationColor(invalid) == QColor(Qt::white), "an invalid colour did not fall back to white");
    require(annotationColor(gap) == QColor(255, 0, 200), "a gap was not the spectrogram's magenta");
    require(annotationColor(plain) == QColor(Qt::white), "a plain annotation was not white");
}

AnnotationBox boxAt(float x0, float x1, float z0, float z1)
{
    AnnotationBox box;
    box.x0 = x0;
    box.x1 = x1;
    box.z0 = z0;
    box.z1 = z1;
    return box;
}

bool onPerimeter(const AnnotationBox &box, QVector3D point)
{
    const bool insideX = point.x() >= box.x0 - 1e-4f && point.x() <= box.x1 + 1e-4f;
    const bool insideZ = point.z() >= box.z0 - 1e-4f && point.z() <= box.z1 + 1e-4f;
    return insideX && insideZ
        && (near(point.x(), box.x0) || near(point.x(), box.x1) || near(point.z(), box.z0) || near(point.z(), box.z1));
}

void test_an_outline_lies_on_the_surface_lifted()
{
    const std::vector<float> dB(20 * 20, -40.0f);
    const SpectrumHeightField flat{20, 20, dB.data(), -100, -40, 0.3f};
    const AnnotationBox box = boxAt(0.2f, 0.8f, 0.225f, 0.7f);

    const auto outline = drapedOutline(box, flat);

    require(outline.size() >= 4, "the outline had no points");
    for (const QVector3D &point : outline) {
        require(onPerimeter(box, point), "an outline point was off the box's edges");
        require(near(point.y(), 0.3f + annotationLift), "an outline point was not on the surface, lifted");
    }
}

void test_an_outline_is_smoothed_over_a_spike_on_its_edge()
{
    // One loud cell whose centre lies on the box's near edge.
    std::vector<float> dB(20 * 20, -100.0f);
    dB[4 * 20 + 10] = -40.0f;
    const SpectrumHeightField field{20, 20, dB.data(), -100, -40, 0.3f};
    const AnnotationBox box = boxAt(0.2f, 0.8f, 4.5f / 20, 0.7f);

    const auto outline = drapedOutline(box, field);

    float highest = 0.0f;
    for (const QVector3D &point : outline)
        highest = std::max(highest, point.y());
    require(highest > 0.2f * 0.3f, "the outline did not rise over the spike at all");
    require(highest < 0.6f * 0.3f, "the outline climbed the spike instead of being smoothed");
}

void test_a_cage_spans_the_box_from_zero_to_the_height()
{
    const AnnotationBox box = boxAt(0.2f, 0.8f, 0.3f, 0.6f);

    const auto corners = cageCorners(box, 0.45f);

    for (int corner = 0; corner < 8; ++corner) {
        require(near(corners[corner].y(), corner < 4 ? 0.0f : 0.45f), "a cage corner was not at 0 or the Height");
        require((near(corners[corner].x(), 0.2f) || near(corners[corner].x(), 0.8f))
                    && (near(corners[corner].z(), 0.3f) || near(corners[corner].z(), 0.6f)),
                "a cage corner was not at a corner of the box");
    }
    for (int corner = 0; corner < 4; ++corner)
        require(near(corners[corner].x(), corners[corner + 4].x()) && near(corners[corner].z(), corners[corner + 4].z()),
                "a top corner was not above its bottom corner");
    require(!near(corners[0].x(), corners[2].x()) && !near(corners[0].z(), corners[2].z()),
            "the corners did not go around the box");
}

void test_hovering_finds_the_smallest_box_under_the_cell()
{
    AnnotationBox large = boxAt(0.0f, 1.0f, 0.0f, 1.0f);
    large.index = 7;
    AnnotationBox small = boxAt(0.4f, 0.6f, 0.4f, 0.6f);
    small.index = 3;
    const std::vector<AnnotationBox> boxes{large, small};

    // Ten rows and ten columns: cell 5 is centred at 0.55, cell 1 at 0.15.
    require(annotationBoxAt(boxes, 10, 10, 5, 5) == 1, "the smaller of two boxes under the cell did not win");
    require(annotationBoxAt(boxes, 10, 10, 1, 1) == 0, "the only box under the cell was not found");
    require(annotationBoxAt({small}, 10, 10, 1, 1) == -1, "a cell outside every box found one");
}

void test_one_stacked_surface_floats_its_labels_as_single_does()
{
    // One surface in Stacked is laid out as Single, with no layer above.
    require(near(annotationLabelHeight(SpectrumLayout::Stacked, 1, 0.3f), 0.40f),
            "a lone stacked surface's labels did not float as Single's");
}

void test_only_a_stacked_layer_with_one_above_has_a_label_ceiling()
{
    const float heightScale = 0.3f;
    const auto placements = surfacePlacements(SpectrumLayout::Stacked, 3, heightScale);

    const float ceiling = annotationLabelCeiling(SpectrumLayout::Stacked, 3, 1, heightScale);

    require(near(placements[1].model.map(QVector3D(0.5f, ceiling, 0.5f)).y(), placements[0].boxMin.y()),
            "a middle layer's ceiling was not the floor of the layer above");
    require(annotationLabelCeiling(SpectrumLayout::Stacked, 3, 0, heightScale) == 0.0f
                && annotationLabelCeiling(SpectrumLayout::Stacked, 1, 0, heightScale) == 0.0f
                && annotationLabelCeiling(SpectrumLayout::SideBySide, 3, 1, heightScale) == 0.0f,
            "a surface with nothing above it had a label ceiling");
}

void test_stacked_labels_float_below_the_layer_above()
{
    const float heightScale = 0.3f;
    const auto placements = surfacePlacements(SpectrumLayout::Stacked, 3, heightScale);

    const float stacked = annotationLabelHeight(SpectrumLayout::Stacked, 3, heightScale);

    require(near(annotationLabelHeight(SpectrumLayout::Single, 1, heightScale), heightScale + 0.10f)
                && near(annotationLabelHeight(SpectrumLayout::SideBySide, 3, heightScale), heightScale + 0.10f),
            "labels did not float 0.10 above the Height");
    require(stacked > heightScale, "stacked labels were not above their own layer");
    for (size_t layer = 1; layer < placements.size(); ++layer)
        require(placements[layer].model.map(QVector3D(0.5f, stacked, 0.5f)).y() < placements[layer - 1].boxMin.y(),
                "a stacked label reached into the layer above");
}

void test_the_nearest_of_two_clashing_labels_is_kept()
{
    const std::vector<LabelCandidate> candidates{
        {QRectF(100, 100, 80, 18), 3.0f},  // far, clashes with the next
        {QRectF(150, 105, 80, 18), 1.0f},  // near
        {QRectF(400, 100, 80, 18), 5.0f},  // far, clear of both
    };

    std::vector<int> kept = placeLabels(candidates);

    std::sort(kept.begin(), kept.end());
    require(kept == std::vector<int>({1, 2}), "the nearer clashing label lost, or a clear label was dropped");
}

} // namespace

Annotation labelled(size_t first, const QString &label)
{
    return Annotation({first, first + 100}, {centreHz - 100, centreHz + 100}, label, QString(), QString(), centreHz);
}

void test_a_transmitter_comes_from_the_labels_tx_field()
{
    const Annotation beacon = labelled(1000, QStringLiteral("802.11b #277 | Beacon | TX fc:3d:73:d7:9e:09 | RX ff:ff:ff:ff:ff:ff"));
    const Annotation ack = labelled(1000, QStringLiteral("802.11b #276 | ACK | RX fc:3d:73:d7:9e:06"));
    const Annotation lookalike = labelled(1000, QStringLiteral("TXOP limit | TX"));

    require(annotationTransmitter(beacon) == "fc:3d:73:d7:9e:09", "the label's TX field was not read");
    require(annotationTransmitter(ack).isEmpty(), "an annotation with only an RX address got a transmitter");
    require(annotationTransmitter(lookalike).isEmpty(), "a field merely starting with TX was read as one");
}

void test_the_extension_key_beats_the_label()
{
    Annotation annotation = labelled(1000, QStringLiteral("Beacon | TX fc:3d:73:d7:9e:09"));
    annotation.transmitterId = QStringLiteral("radio-7");

    require(annotationTransmitter(annotation) == "radio-7", "the file's transmitter key did not win over the label");
}

void test_transmitters_get_distinct_colours_in_order_of_first_appearance()
{
    std::vector<Annotation> first;
    std::vector<Annotation> second;
    for (int id = 0; id < 22; ++id)
        first.push_back(labelled(5000 - 100 * id, QStringLiteral("x | TX id-%1").arg(id)));
    second.push_back(labelled(10, QStringLiteral("x | TX id-21")));
    second.push_back(labelled(20, QStringLiteral("ACK | RX id-3")));

    const auto colors = transmitterColors({&first, &second});

    require(colors.size() == 22, "every transmitter, and only transmitters, did not get a colour");
    QSet<QRgb> distinct;
    for (const QColor &color : colors)
        distinct.insert(color.rgb());
    require(distinct.size() == 22, "two transmitters shared a colour");
    // id-21 appears first (sample 10, on the second channel), then id-20 at 3000 on the first.
    require(transmitterColors({&second}).value("id-21") == colors.value("id-21")
                && transmitterColors({&second, &first}) == colors,
            "colours depended on channel order instead of first appearance");
}

void test_colouring_by_transmitter_greys_boxes_without_one()
{
    const SpectrumGrid grid = tenByTwoGrid();
    const std::vector<Annotation> annotations{labelled(1100, QStringLiteral("Beacon | TX aa")),
                                              labelled(1500, QStringLiteral("ACK | RX aa"))};
    auto boxes = annotationBoxes(annotations, false, {}, grid);
    const QHash<QString, QColor> colors{{QStringLiteral("aa"), QColor(1, 2, 3)}};

    colorByTransmitter(boxes, colors);

    require(boxes.size() == 2 && boxes[0].transmitter == "aa" && boxes[0].color == QColor(1, 2, 3),
            "a box was not drawn in its transmitter's colour");
    require(boxes[1].transmitter.isEmpty() && boxes[1].color == noTransmitterColor,
            "a box without a transmitter was not grey");
}

void test_a_label_breaks_into_one_line_per_field()
{
    const QString label = QStringLiteral("802.11b #277 | Beacon | 11 Mb/s | TX fc:3d:73:d7:9e:09 | RX ff:ff:ff:ff:ff:ff");

    const QStringList lines = annotationLabelLines(label);

    require(lines == QStringList({"802.11b #277", "Beacon", "11 Mb/s", "TX fc:3d:73:d7:9e:09", "RX ff:ff:ff:ff:ff:ff"}),
            "a label was not broken at its bars");
}

void test_a_label_without_bars_or_with_empty_fields_keeps_its_text()
{
    require(annotationLabelLines(QStringLiteral("frame")) == QStringList({"frame"}),
            "a label without bars was changed");
    require(annotationLabelLines(QStringLiteral("a |  | b | ")) == QStringList({"a", "b"}),
            "empty fields became blank lines");
    require(annotationLabelLines(QStringLiteral("a|b")) == QStringList({"a|b"}),
            "a bar without spaces around it split the label");
}

int main()
{
    try {
        test_a_box_lands_where_the_axes_put_its_frequencies_and_times();
        test_a_label_breaks_into_one_line_per_field();
        test_a_transmitter_comes_from_the_labels_tx_field();
        test_the_extension_key_beats_the_label();
        test_transmitters_get_distinct_colours_in_order_of_first_appearance();
        test_colouring_by_transmitter_greys_boxes_without_one();
        test_a_label_without_bars_or_with_empty_fields_keeps_its_text();
        test_a_box_is_clipped_to_the_surface();
        test_annotations_outside_the_window_or_band_have_no_box();
        test_lanes_markers_and_tune_transitions_have_no_box();
        test_the_timeline_filter_keeps_only_its_annotations();
        test_a_box_carries_its_label_comment_and_colour();
        test_the_colour_falls_back_to_the_spectrograms();
        test_an_outline_lies_on_the_surface_lifted();
        test_an_outline_is_smoothed_over_a_spike_on_its_edge();
        test_a_cage_spans_the_box_from_zero_to_the_height();
        test_hovering_finds_the_smallest_box_under_the_cell();
        test_stacked_labels_float_below_the_layer_above();
        test_one_stacked_surface_floats_its_labels_as_single_does();
        test_only_a_stacked_layer_with_one_above_has_a_label_ceiling();
        test_the_nearest_of_two_clashing_labels_is_kept();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
