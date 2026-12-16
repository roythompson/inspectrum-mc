/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "dockpanels.h"

#include <algorithm>
#include <memory>
#include <vector>

void followAnyDockVisible(const QList<QDockWidget *> &docks, QObject *context, std::function<void(bool)> apply)
{
    // Kept from the signals: a dock reports itself hidden before isVisible() says so.
    auto onScreen = std::make_shared<std::vector<bool>>();
    for (QDockWidget *dock : docks)
        onScreen->push_back(dock->isVisible());
    const auto report = [onScreen, apply] {
        apply(std::any_of(onScreen->begin(), onScreen->end(), [](bool visible) { return visible; }));
    };
    for (int index = 0; index < docks.size(); ++index) {
        QObject::connect(docks[index], &QDockWidget::visibilityChanged, context, [onScreen, report, index](bool visible) {
            (*onScreen)[static_cast<size_t>(index)] = visible;
            report();
        });
    }
    report();
}

void dockSideBySide(QMainWindow *window, QDockWidget *left, QDockWidget *right)
{
    for (QDockWidget *dock : {left, right}) {
        dock->setFloating(false);
        // Adding again takes a dock out of any tab group, which splitDockWidget would otherwise join.
        window->addDockWidget(Qt::TopDockWidgetArea, dock);
        dock->show();
    }
    window->splitDockWidget(left, right, Qt::Horizontal);
    const int width = window->width() / 2;
    window->resizeDocks({left, right}, {width, width}, Qt::Horizontal);
    window->resizeDocks({left}, {window->height() * 2 / 5}, Qt::Vertical);
}
