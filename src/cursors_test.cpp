/* Copyright (C) 2026, Roy Thompson
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <QApplication>
#include <QCursor>
#include <QMouseEvent>
#include <QWidget>
#include <cstdio>
#include "cursors.h"
#include "qtmaccompat.h"

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QWidget viewport;
    viewport.resize(240, 100);
    viewport.show();
    app.processEvents();
    Cursors cursors(&viewport);
    cursors.setSelection({40, 160});
    auto mouse = [&](QEvent::Type type, int x, Qt::MouseButton button,
                     Qt::MouseButtons buttons) {
        QMouseEvent event(type, QPointF(x, 50), button, buttons, Qt::NoModifier);
        return cursors.mouseEvent(type, &event);
    };
    auto fail = [](const char *text) { std::fprintf(stderr, "%s\n", text); return 1; };
    mouse(QEvent::MouseMove, 100, Qt::NoButton, Qt::NoButton);
    if (!QApplication::overrideCursor()
        || QApplication::overrideCursor()->shape() != QtMacCompat::selectionMoveCursorShape())
        return fail("selection hover cursor missing");
    if (!mouse(QEvent::MouseButtonPress, 100, Qt::LeftButton, Qt::LeftButton))
        return fail("selection drag did not start");
    mouse(QEvent::MouseMove, 130, Qt::NoButton, Qt::LeftButton);
    if (cursors.selection().minimum != 70 || cursors.selection().maximum != 190)
        return fail("selection drag did not move both boundaries");
    if (!mouse(QEvent::MouseButtonRelease, 130, Qt::LeftButton, Qt::NoButton))
        return fail("selection drag did not finish");
    cursors.leaveEvent();
    if (QApplication::overrideCursor()) return fail("selection cursor not restored");

    mouse(QEvent::MouseMove, 70, Qt::NoButton, Qt::NoButton);
    if (!QApplication::overrideCursor()
        || QApplication::overrideCursor()->shape() != Qt::SizeHorCursor)
        return fail("boundary resize cursor missing");
    mouse(QEvent::MouseButtonPress, 70, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, 80, Qt::NoButton, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, 80, Qt::LeftButton, Qt::NoButton);
    if (cursors.selection().minimum != 80 || cursors.selection().maximum != 190)
        return fail("boundary resize failed");
    cursors.leaveEvent();
    if (QApplication::overrideCursor()) return fail("boundary cursor not restored");
    app.processEvents();
    std::printf("PASS: selection hover, move, boundary resize and cursor restoration (%s, Qt %s)\n",
                qPrintable(QApplication::platformName()), qVersion());
    return 0;
}
