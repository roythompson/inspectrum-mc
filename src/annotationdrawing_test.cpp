/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "annotationdialog.h"
#include "spectrogramplot.h"
#include <QPainter>
#include "plotview.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <QApplication>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

class SilentSource : public SampleSource<std::complex<float>>
{
public:
    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t length) override
    {
        if (start + length > count())
            return nullptr;
        return std::unique_ptr<std::complex<float>[]>(new std::complex<float>[length]());
    }
    size_t count() override { return 2000000; }
    double rate() override { return 1000.0; }
    float relativeBandwidth() override { return 1.0f; }
};

void test_annotation_layer_tracks_edits_filters_and_playback_pages()
{
    auto source = std::make_shared<SilentSource>();
    source->annotationList.emplace_back(range_t<size_t>{5120, 51200},
        range_t<double>{-100.0, 100.0}, QStringLiteral("Burst"), QString());
    SpectrogramPlot plot(source);
    auto render = [&](size_t start) {
        QImage image(640, 400, QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(2);
        image.fill(Qt::black);
        QPainter painter(&image);
        QRect rect(0, 0, 320, 200);
        plot.paintFront(painter, rect, {start, start + 320 * 512});
        painter.end();
        return image;
    };
    const QImage first = render(0);
    require(render(0) == first && plot.annotationAt({50, 100}) == 0,
            "repeat draw lost the annotation or its target");
    source->annotationList[0].label = QStringLiteral("Edited label");
    require(render(0) != first, "a same-size list edit left a stale label");
    plot.setSelectedAnnotation(5120, 0);
    const QImage selected = render(0);
    plot.clearSelectedAnnotation();
    require(render(0) != selected, "selection remained painted");
    plot.setAnnotationVisibilityFilter(true, {});
    const QImage hidden = render(0);
    require(plot.annotationAt({50, 100}) == -1, "filtered annotation stayed clickable");
    plot.setAnnotationVisibilityFilter(false, {});
    require(render(0) != hidden && render(1000000) == hidden,
            "page turn left an annotation on screen");
}

// A unit-amplitude tone at +250 Hz. With burstsOnly it sounds only in samples
// 2560 to 3584 of every 4096, so at 1:4 time decimation of a 1024-point FFT
// just the last of each column's four FFT lines holds it.
class ToneSource : public SampleSource<std::complex<float>>
{
public:
    explicit ToneSource(bool burstsOnly) : burstsOnly(burstsOnly) {}
    std::unique_ptr<std::complex<float>[]> getSamples(size_t start, size_t length) override
    {
        if (start + length > count())
            return nullptr;
        std::unique_ptr<std::complex<float>[]> samples(new std::complex<float>[length]());
        for (size_t index = 0; index < length; ++index) {
            const size_t sample = start + index;
            const size_t phase = sample % 4096;
            if (!burstsOnly || (phase >= 2560 && phase < 3584))
                samples[index] = std::polar(1.0f, static_cast<float>(
                    2.0 * M_PI * 250.0 * static_cast<double>(sample % 4) / 1000.0));
        }
        return samples;
    }
    size_t count() override { return 2000000; }
    double rate() override { return 1000.0; }
    float relativeBandwidth() override { return 1.0f; }

private:
    bool burstsOnly;
};

struct DrawnBox
{
    int channel;
    quint64 sampleStart;
    quint64 sampleEnd;
    double lowerHz;
    double upperHz;
};

struct ChangedBox
{
    int channel;
    int annotationIndex;
    quint64 sampleStart;
    quint64 sampleEnd;
    double lowerHz;
    double upperHz;
};

struct MovedBox
{
    int fromChannel;
    int annotationIndex;
    int toChannel;
    quint64 sampleStart;
    quint64 sampleEnd;
    double lowerHz;
    double upperHz;
};

struct Hover
{
    quint64 sample = 0;
    double frequencyHz = 0.0;
    bool valid = false;
};

class Fixture
{
public:
    std::shared_ptr<SilentSource> source = std::make_shared<SilentSource>();
    PlotView view{source};
    std::vector<DrawnBox> drawn;
    std::vector<ChangedBox> changed;
    std::vector<MovedBox> moved;
    Hover hover;

    Fixture()
    {
        QObject::connect(&view, &PlotView::annotationExtentChanged,
                         [this](int channel, int annotationIndex, quint64 start,
                                quint64 end, double lowerHz, double upperHz) {
                             changed.push_back({channel, annotationIndex, start, end,
                                                lowerHz, upperHz});
                         });
        QObject::connect(&view, &PlotView::annotationMovedToChannel,
                         [this](int fromChannel, int annotationIndex, int toChannel,
                                quint64 start, quint64 end, double lowerHz, double upperHz) {
                             moved.push_back({fromChannel, annotationIndex, toChannel, start,
                                              end, lowerHz, upperHz});
                         });
        QObject::connect(&view, &PlotView::annotationDrawn,
                         [this](int channel, quint64 start, quint64 end,
                                double lowerHz, double upperHz) {
                             drawn.push_back({channel, start, end, lowerHz, upperHz});
                         });
        QObject::connect(&view, &PlotView::hoverPositionChanged,
                         [this](quint64 sample, double, double frequencyHz, QString,
                                bool valid) { hover = {sample, frequencyHz, valid}; });
        view.setSampleRate(1000.0);
        view.resize(900, 700);
        view.show();
        QApplication::processEvents();
    }

    void send(QEvent::Type type, QPoint position, Qt::MouseButton button,
              Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers)
    {
        QMouseEvent event(type, QPointF(position), button, buttons, modifiers);
        QApplication::sendEvent(view.viewport(), &event);
    }

    Hover hoverAt(QPoint position)
    {
        send(QEvent::MouseMove, position, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        return hover;
    }

    // The first viewport row over the spectrogram, below the time ruler.
    int spectrogramTop()
    {
        for (int y = 0; y < view.viewport()->height(); ++y) {
            if (hoverAt(QPoint(50, y)).valid)
                return y;
        }
        throw std::runtime_error("the spectrogram was not found in the view");
    }

    void showTwoChannels()
    {
        view.setChannels({{source, QStringLiteral("A")},
                          {std::make_shared<SilentSource>(), QStringLiteral("B")}});
        // Tall enough to show both stacked channels, each about 1024 rows high.
        view.resize(900, 2300);
        QApplication::processEvents();
    }

    // Frequency falls down a spectrogram, so it jumps back up where the next channel starts.
    int nextChannelTop(int top)
    {
        double previous = hoverAt(QPoint(50, top)).frequencyHz;
        for (int y = top + 1; y < view.viewport()->height(); ++y) {
            const Hover below = hoverAt(QPoint(50, y));
            if (below.valid && below.frequencyHz > previous)
                return y;
            previous = below.frequencyHz;
        }
        throw std::runtime_error("a second channel was not found in the view");
    }

    // An annotation painted over x 200 to 400 and y top+50 to top+150.
    Annotation annotationOverBox(int top, int manualId)
    {
        const quint64 start = hoverAt(QPoint(200, top + 50)).sample;
        const double upperHz = hover.frequencyHz;
        const quint64 end = hoverAt(QPoint(400, top + 150)).sample;
        const double lowerHz = hover.frequencyHz;
        Annotation annotation({start, end}, {lowerHz, upperHz}, QStringLiteral("Burst"),
                              QString(), QStringLiteral("manual"));
        annotation.manualId = manualId;
        return annotation;
    }

    void showAnnotation(const Annotation &annotation)
    {
        source->annotationList.push_back(annotation);
        view.viewport()->repaint();
    }

    void drag(QPoint from, QPoint to, Qt::KeyboardModifiers modifiers)
    {
        send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton, modifiers);
        send(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton, modifiers);
        send(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton, modifiers);
    }
};

void test_shift_drag_draws_a_box_over_the_dragged_time_and_frequency()
{
    Fixture fixture;
    const int top = fixture.spectrogramTop();
    const QPoint from(100, top + 40);
    const QPoint to(300, top + 120);
    const Hover topLeft = fixture.hoverAt(from);
    const Hover bottomRight = fixture.hoverAt(to);

    fixture.drag(from, to, Qt::ShiftModifier);

    require(fixture.drawn.size() == 1, "Shift+drag did not draw one annotation box");
    const DrawnBox box = fixture.drawn[0];
    require(box.channel == 0, "the box was drawn on the wrong channel");
    require(box.sampleStart <= topLeft.sample && bottomRight.sample < box.sampleEnd,
            "the box does not span the dragged time");
    require(box.upperHz == topLeft.frequencyHz && box.lowerHz == bottomRight.frequencyHz,
            "the box does not span the dragged frequencies");
}

void test_box_drawn_after_scrolling_down_spans_the_dragged_frequencies()
{
    Fixture fixture;
    fixture.view.verticalScrollBar()->setValue(200);
    QApplication::processEvents();
    const int top = fixture.spectrogramTop();
    const QPoint from(100, top + 40);
    const QPoint to(300, top + 120);
    const Hover topLeft = fixture.hoverAt(from);
    const Hover bottomRight = fixture.hoverAt(to);

    fixture.drag(from, to, Qt::ShiftModifier);

    require(fixture.drawn.size() == 1, "Shift+drag did not draw one annotation box");
    require(fixture.drawn[0].upperHz == topLeft.frequencyHz
            && fixture.drawn[0].lowerHz == bottomRight.frequencyHz,
            "after scrolling, the box does not span the dragged frequencies");
}

void test_top_edge_dragged_after_scrolling_down_lands_under_the_pointer()
{
    Fixture fixture;
    fixture.view.verticalScrollBar()->setValue(200);
    QApplication::processEvents();
    const int top = fixture.spectrogramTop();
    const Annotation annotation = fixture.annotationOverBox(top, 0);
    const Hover dropped = fixture.hoverAt(QPoint(300, top + 20));
    fixture.showAnnotation(annotation);

    fixture.drag(QPoint(300, top + 50), QPoint(300, top + 20), Qt::NoModifier);

    require(fixture.changed.size() == 1, "dragging the top edge did not resize the annotation");
    require(fixture.changed[0].upperHz == dropped.frequencyHz,
            "after scrolling, the top edge did not land under the pointer");
}

void test_shift_drag_upwards_still_draws_low_to_high()
{
    Fixture fixture;
    const int top = fixture.spectrogramTop();

    fixture.drag(QPoint(300, top + 120), QPoint(100, top + 40), Qt::ShiftModifier);

    require(fixture.drawn.size() == 1
            && fixture.drawn[0].sampleStart < fixture.drawn[0].sampleEnd
            && fixture.drawn[0].lowerHz < fixture.drawn[0].upperHz,
            "a box dragged right to left and bottom to top came out inverted");
}

void test_shift_click_without_dragging_draws_nothing()
{
    Fixture fixture;
    const int top = fixture.spectrogramTop();

    fixture.drag(QPoint(100, top + 40), QPoint(102, top + 41), Qt::ShiftModifier);

    require(fixture.drawn.empty(), "a Shift+click drew an annotation box");
}

void test_plain_drag_draws_nothing()
{
    Fixture fixture;
    const int top = fixture.spectrogramTop();

    fixture.drag(QPoint(100, top + 40), QPoint(300, top + 120), Qt::NoModifier);

    require(fixture.drawn.empty(), "a drag without Shift drew an annotation box");
}

void test_hovering_a_side_edge_shows_a_resize_cursor()
{
    Fixture fixture;
    const int top = fixture.spectrogramTop();
    fixture.showAnnotation(fixture.annotationOverBox(top, 0));

    fixture.hoverAt(QPoint(400, top + 100));

    require(fixture.view.viewport()->cursor().shape() == Qt::SizeHorCursor,
            "hovering the right edge of an annotation did not show a resize cursor");
}

void test_dragging_the_right_edge_moves_only_the_end()
{
    Fixture fixture;
    const int top = fixture.spectrogramTop();
    const Annotation annotation = fixture.annotationOverBox(top, 0);
    const quint64 beforeNewEnd = fixture.hoverAt(QPoint(499, top + 100)).sample;
    const quint64 afterNewEnd = fixture.hoverAt(QPoint(500, top + 100)).sample;
    fixture.showAnnotation(annotation);

    fixture.drag(QPoint(400, top + 100), QPoint(500, top + 100), Qt::NoModifier);

    require(fixture.changed.size() == 1, "dragging the right edge did not resize the annotation");
    const ChangedBox box = fixture.changed[0];
    require(box.channel == 0 && box.annotationIndex == 0, "the wrong annotation was resized");
    require(box.sampleStart == annotation.sampleRange.minimum
            && box.lowerHz == annotation.frequencyRange.minimum
            && box.upperHz == annotation.frequencyRange.maximum,
            "dragging the right edge changed another edge");
    require(box.sampleEnd > beforeNewEnd && box.sampleEnd <= afterNewEnd,
            "the end did not follow the dragged edge");
    require(fixture.drawn.empty(), "resizing also drew a new annotation");
}

void test_dragging_the_top_edge_moves_only_the_upper_frequency()
{
    Fixture fixture;
    const int top = fixture.spectrogramTop();
    const Annotation annotation = fixture.annotationOverBox(top, 0);
    const double newUpperHz = fixture.hoverAt(QPoint(300, top + 20)).frequencyHz;
    fixture.showAnnotation(annotation);

    fixture.drag(QPoint(300, top + 50), QPoint(300, top + 20), Qt::NoModifier);

    require(fixture.changed.size() == 1, "dragging the top edge did not resize the annotation");
    const ChangedBox box = fixture.changed[0];
    require(box.sampleStart == annotation.sampleRange.minimum
            && box.sampleEnd == annotation.sampleRange.maximum
            && box.lowerHz == annotation.frequencyRange.minimum,
            "dragging the top edge changed another edge");
    require(box.upperHz == newUpperHz, "the upper frequency did not follow the dragged edge");
}

void test_hovering_inside_shows_a_move_cursor()
{
    Fixture fixture;
    const int top = fixture.spectrogramTop();
    fixture.showAnnotation(fixture.annotationOverBox(top, 0));

    fixture.hoverAt(QPoint(300, top + 100));

    require(fixture.view.viewport()->cursor().shape() == Qt::SizeAllCursor,
            "hovering inside an annotation did not show a move cursor");
}

void test_dragging_inside_moves_the_whole_annotation()
{
    Fixture fixture;
    const int top = fixture.spectrogramTop();
    const Annotation annotation = fixture.annotationOverBox(top, 0);
    const Hover from = fixture.hoverAt(QPoint(300, top + 100));
    const Hover to = fixture.hoverAt(QPoint(350, top + 120));
    fixture.showAnnotation(annotation);

    fixture.drag(QPoint(300, top + 100), QPoint(350, top + 120), Qt::NoModifier);

    require(fixture.changed.size() == 1, "dragging inside the box did not move the annotation");
    const ChangedBox box = fixture.changed[0];
    const quint64 shift = to.sample - from.sample;
    const double frequencyShift = to.frequencyHz - from.frequencyHz;
    require(box.sampleStart == annotation.sampleRange.minimum + shift
            && box.sampleEnd == annotation.sampleRange.maximum + shift,
            "the annotation did not move by the dragged time");
    require(std::abs(box.lowerHz - (annotation.frequencyRange.minimum + frequencyShift)) < 1e-6
            && std::abs(box.upperHz - (annotation.frequencyRange.maximum + frequencyShift)) < 1e-6,
            "the annotation did not move by the dragged frequency");
}

void test_clicking_inside_still_selects_the_annotation()
{
    Fixture fixture;
    const int top = fixture.spectrogramTop();
    fixture.showAnnotation(fixture.annotationOverBox(top, 0));
    int activated = 0;
    QObject::connect(&fixture.view, &PlotView::annotationActivated,
                     [&activated](quint64, int, double, int) { ++activated; });

    fixture.drag(QPoint(300, top + 100), QPoint(301, top + 100), Qt::NoModifier);

    require(activated == 1 && fixture.changed.empty(),
            "a click inside the box did not select it, or it moved the box");
}

void test_clicking_inside_an_annotation_while_playing_pauses_there()
{
    Fixture fixture;
    const int top = fixture.spectrogramTop();
    fixture.showAnnotation(fixture.annotationOverBox(top, 0));
    const quint64 under = fixture.hoverAt(QPoint(300, top + 100)).sample;
    fixture.view.setPlayhead(fixture.hoverAt(QPoint(100, top + 100)).sample, true);
    int activated = 0;
    QObject::connect(&fixture.view, &PlotView::annotationActivated,
                     [&activated](quint64, int, double, int) { ++activated; });
    std::vector<quint64> requested;
    QObject::connect(&fixture.view, &PlotView::playheadRequested,
                     [&requested](quint64 sample) { requested.push_back(sample); });

    fixture.drag(QPoint(300, top + 100), QPoint(301, top + 100), Qt::NoModifier);
    const std::vector<quint64> whilePlaying = requested;
    // Paused, a click away from the box must not finish an edit the first click began.
    fixture.view.setPlayhead(under, false);
    fixture.drag(QPoint(600, top + 300), QPoint(600, top + 300), Qt::NoModifier);

    require(whilePlaying.size() == 1, "a click on an annotation while playing did not ask to pause");
    require(whilePlaying[0] >= under - 2 && whilePlaying[0] <= under + 2,
            "the pause was not at the sample under the pointer");
    require(activated == 0 && fixture.changed.empty(),
            "a click while playing selected or moved the annotation, then or at the next click");
}

void test_recorder_annotation_is_not_resizable_or_movable()
{
    Fixture fixture;
    const int top = fixture.spectrogramTop();
    fixture.showAnnotation(fixture.annotationOverBox(top, -1));

    fixture.drag(QPoint(400, top + 100), QPoint(500, top + 100), Qt::NoModifier);
    fixture.drag(QPoint(300, top + 100), QPoint(350, top + 100), Qt::NoModifier);

    require(fixture.changed.empty(), "an annotation from the recording was resized or moved");
}

void test_dragging_inside_onto_another_channel_moves_the_annotation_there()
{
    Fixture fixture;
    fixture.showTwoChannels();
    const int top = fixture.spectrogramTop();
    const int secondTop = fixture.nextChannelTop(top);
    const Annotation annotation = fixture.annotationOverBox(top, 0);
    const Hover from = fixture.hoverAt(QPoint(300, top + 100));
    const Hover to = fixture.hoverAt(QPoint(350, secondTop + 120));
    fixture.showAnnotation(annotation);

    fixture.drag(QPoint(300, top + 100), QPoint(350, secondTop + 120), Qt::NoModifier);

    require(fixture.changed.empty() && fixture.moved.size() == 1,
            "dropping the box on another channel did not move it there");
    const MovedBox box = fixture.moved[0];
    require(box.fromChannel == 0 && box.annotationIndex == 0 && box.toChannel == 1,
            "the annotation did not move from the first channel to the second");
    const quint64 shift = to.sample - from.sample;
    const double frequencyShift = to.frequencyHz - from.frequencyHz;
    require(box.sampleStart == annotation.sampleRange.minimum + shift
            && box.sampleEnd == annotation.sampleRange.maximum + shift,
            "the annotation did not move by the dragged time");
    require(std::abs(box.lowerHz - (annotation.frequencyRange.minimum + frequencyShift)) < 1e-6
            && std::abs(box.upperHz - (annotation.frequencyRange.maximum + frequencyShift)) < 1e-6,
            "the annotation did not land at the dropped frequency");
}

void test_dragging_an_edge_onto_another_channel_resizes_within_its_own()
{
    Fixture fixture;
    fixture.showTwoChannels();
    const int top = fixture.spectrogramTop();
    const int secondTop = fixture.nextChannelTop(top);
    fixture.showAnnotation(fixture.annotationOverBox(top, 0));

    fixture.drag(QPoint(300, top + 150), QPoint(300, secondTop + 50), Qt::NoModifier);

    require(fixture.moved.empty() && fixture.changed.size() == 1
            && fixture.changed[0].channel == 0,
            "dragging an edge over another channel moved the annotation off its own");
}

struct HoverPower
{
    double frequencyHz = 0.0;
    double powerDb = 0.0;
};

// Hovers down one column and returns the loudest power reported, with its frequency.
HoverPower loudestHoverPower(std::shared_ptr<ToneSource> tone, int timeDecimation)
{
    PlotView view(tone);
    HoverPower reading;
    double frequencyHz = 0.0;
    double powerDb = 0.0;
    bool valid = false;
    QObject::connect(&view, &PlotView::hoverPositionChanged,
                     [&](quint64, double, double frequency, QString, bool isValid,
                         double power) {
                         frequencyHz = frequency;
                         powerDb = power;
                         valid = isValid;
                     });
    view.setSampleRate(1000.0);
    view.resize(900, 700);
    view.show();
    view.setFFTAndZoom(1024, 1, timeDecimation);
    QApplication::processEvents();

    reading.powerDb = -std::numeric_limits<double>::infinity();
    for (int y = 0; y < view.viewport()->height(); ++y) {
        QMouseEvent move(QEvent::MouseMove, QPointF(300, y), Qt::NoButton, Qt::NoButton,
                         Qt::NoModifier);
        QApplication::sendEvent(view.viewport(), &move);
        if (valid && powerDb > reading.powerDb)
            reading = {frequencyHz, powerDb};
    }
    return reading;
}

void test_hover_power_reads_the_tone_at_its_frequency()
{
    const HoverPower loudest = loudestHoverPower(std::make_shared<ToneSource>(false), 1);

    // A unit tone through a Hann window reads 20·log10(0.5) dB in its own bin.
    require(std::abs(loudest.powerDb - -6.02) < 0.1,
            "the hover power was not the tone's power");
    // The row painted with the 250 Hz bin reports its centre, half a 1000/1024 Hz bin higher.
    require(std::abs(loudest.frequencyHz - (250.0 + 0.5 * 1000.0 / 1024.0)) < 0.1,
            "the loudest hover power was not on the row painted with the tone's bin");
}

void test_hover_power_holds_the_loudest_line_of_a_decimated_column()
{
    const HoverPower loudest = loudestHoverPower(std::make_shared<ToneSource>(true), 4);

    require(std::abs(loudest.powerDb - -6.02) < 0.1,
            "the hover power missed a burst the decimated column's pixel shows");
}

void test_dialog_needs_a_label()
{
    AnnotationDialog dialog(QStringLiteral("New annotation"), QString(), QString(), nullptr);
    auto *labelEdit = dialog.findChild<QLineEdit *>(QStringLiteral("annotationLabelEdit"));
    auto *ok = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
    require(labelEdit && ok, "the dialog has no label field or OK button");
    require(!ok->isEnabled(), "OK is enabled before a label is entered");

    labelEdit->setText(QStringLiteral("  "));
    require(!ok->isEnabled(), "a blank label enabled OK");
    labelEdit->setText(QStringLiteral("Burst"));

    require(ok->isEnabled(), "entering a label did not enable OK");
}

void test_dialog_returns_the_label_and_notes()
{
    AnnotationDialog dialog(QStringLiteral("Edit annotation"), QStringLiteral("Burst"),
                            QStringLiteral("seen twice"), nullptr);
    auto *labelEdit = dialog.findChild<QLineEdit *>(QStringLiteral("annotationLabelEdit"));
    auto *notesEdit = dialog.findChild<QPlainTextEdit *>(QStringLiteral("annotationNotesEdit"));
    require(labelEdit->text() == "Burst" && notesEdit->toPlainText() == "seen twice",
            "the dialog did not start with the annotation's label and notes");

    labelEdit->setText(QStringLiteral(" Hopper "));
    notesEdit->setPlainText(QStringLiteral("three hops"));

    require(dialog.label() == "Hopper" && dialog.notes() == "three hops",
            "the dialog did not return the entered label and notes");
}

}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    try {
        test_annotation_layer_tracks_edits_filters_and_playback_pages();
        test_shift_drag_draws_a_box_over_the_dragged_time_and_frequency();
        test_box_drawn_after_scrolling_down_spans_the_dragged_frequencies();
        test_top_edge_dragged_after_scrolling_down_lands_under_the_pointer();
        test_shift_drag_upwards_still_draws_low_to_high();
        test_shift_click_without_dragging_draws_nothing();
        test_plain_drag_draws_nothing();
        test_hovering_a_side_edge_shows_a_resize_cursor();
        test_dragging_the_right_edge_moves_only_the_end();
        test_dragging_the_top_edge_moves_only_the_upper_frequency();
        test_hovering_inside_shows_a_move_cursor();
        test_dragging_inside_moves_the_whole_annotation();
        test_clicking_inside_still_selects_the_annotation();
        test_clicking_inside_an_annotation_while_playing_pauses_there();
        test_recorder_annotation_is_not_resizable_or_movable();
        test_dragging_inside_onto_another_channel_moves_the_annotation_there();
        test_dragging_an_edge_onto_another_channel_resizes_within_its_own();
        test_hover_power_reads_the_tone_at_its_frequency();
        test_hover_power_holds_the_loudest_line_of_a_decimated_column();
        test_dialog_needs_a_label();
        test_dialog_returns_the_label_and_notes();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
