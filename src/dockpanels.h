/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QDockWidget>
#include <QList>
#include <QMainWindow>
#include <functional>

// Calls apply with whether any of the docks is on screen, now and whenever that changes.
// A dock tabbed behind another counts as off screen.
void followAnyDockVisible(const QList<QDockWidget *> &docks, QObject *context, std::function<void(bool)> apply);

// Docks both across the top of the window, left beside right at equal widths, and shows them.
void dockSideBySide(QMainWindow *window, QDockWidget *left, QDockWidget *right);
