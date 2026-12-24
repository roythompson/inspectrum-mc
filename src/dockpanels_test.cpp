/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "dockpanels.h"

#include <QApplication>
#include <QLabel>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {

void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

struct Window
{
    QMainWindow window;
    QDockWidget *first = new QDockWidget(QStringLiteral("Periodogram"), &window);
    QDockWidget *second = new QDockWidget(QStringLiteral("3D Spectrum"), &window);

    Window()
    {
        window.setCentralWidget(new QLabel(QStringLiteral("spectrogram")));
        window.resize(1200, 800);
        first->setWidget(new QLabel(QStringLiteral("one")));
        second->setWidget(new QLabel(QStringLiteral("two")));
        window.addDockWidget(Qt::RightDockWidgetArea, first);
        window.addDockWidget(Qt::RightDockWidgetArea, second);
        first->hide();
        second->hide();
        window.show();
        QApplication::processEvents();
    }
};

void test_the_playhead_shows_while_either_panel_is_on_screen()
{
    Window setup;
    bool shown = true;
    followAnyDockVisible({setup.first, setup.second}, &setup.window, [&](bool visible) { shown = visible; });

    require(!shown, "the playhead showed with both panels closed");
    setup.second->show();
    QApplication::processEvents();
    require(shown, "the playhead did not show with only the second panel open");
    setup.first->show();
    setup.second->hide();
    QApplication::processEvents();
    require(shown, "the playhead did not show with only the first panel open");
    setup.first->hide();
    QApplication::processEvents();
    require(!shown, "the playhead stayed after both panels closed");
}

void test_the_playhead_shows_whichever_tab_is_in_front()
{
    Window setup;
    setup.first->show();
    setup.second->show();
    setup.window.tabifyDockWidget(setup.first, setup.second);
    QApplication::processEvents();
    bool shown = false;
    followAnyDockVisible({setup.first, setup.second}, &setup.window, [&](bool visible) { shown = visible; });

    setup.second->raise();
    QApplication::processEvents();
    require(shown, "the playhead hid with the second panel's tab in front");
    setup.first->raise();
    QApplication::processEvents();

    require(shown, "the playhead hid with the first panel's tab in front");
}

void test_side_by_side_docks_both_across_the_top_at_equal_widths()
{
    Window setup;
    setup.first->show();
    setup.second->show();
    setup.window.tabifyDockWidget(setup.first, setup.second);
    setup.second->setFloating(true);
    QApplication::processEvents();

    dockSideBySide(&setup.window, setup.first, setup.second);
    QApplication::processEvents();

    require(setup.first->isVisible() && setup.second->isVisible(), "a panel was not shown");
    require(!setup.first->isFloating() && !setup.second->isFloating(), "a panel was left floating");
    require(setup.window.dockWidgetArea(setup.first) == Qt::TopDockWidgetArea
                && setup.window.dockWidgetArea(setup.second) == Qt::TopDockWidgetArea,
            "the panels were not docked across the top");
    require(setup.window.tabifiedDockWidgets(setup.first).isEmpty(), "the panels were left as tabs");
    require(setup.first->geometry().right() < setup.second->geometry().left(), "the first panel was not on the left");
    require(std::abs(setup.first->width() - setup.second->width()) < 40, "the panels were not equally wide");
}

} // namespace

int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    try {
        test_the_playhead_shows_while_either_panel_is_on_screen();
        test_the_playhead_shows_whichever_tab_is_in_front();
        test_side_by_side_docks_both_across_the_top_at_equal_widths();
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
