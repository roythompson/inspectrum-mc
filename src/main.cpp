/*
 *  Copyright (C) 2015, Mike Walters <mike@flomp.net>
 *  Copyright (C) 2026, Roy Thompson
 *
 *  This file is part of inspectrum.
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include "qtmaccompat.h"

#include "mainwindow.h"
#include "sigmfextension.h"

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    a.setApplicationName("inspectrum-mc");
    a.setOrganizationName("inspectrum-mc");
    const bool useRuntimeIcon = !QtMacCompat::needsCocoaImageWorkaround();
    if (useRuntimeIcon)
        a.setWindowIcon(QIcon(QStringLiteral(":/icons/inspectrum-mc.png")));

    MainWindow mainWin;

    QCommandLineParser parser;
    parser.setApplicationDescription("spectrum viewer");
    parser.addHelpOption();
    parser.addPositionalArgument("file", QCoreApplication::translate(
        "main", "One or more files to view together."), "[file...]");

    // Add options
    QCommandLineOption rateOption(QStringList() << "r" << "rate",
                                  QCoreApplication::translate("main", "Set sample rate."),
                                  QCoreApplication::translate("main", "Hz"));
    parser.addOption(rateOption);
    QCommandLineOption formatOption(QStringList() << "f" << "format",
                                  QCoreApplication::translate("main", "Set file format, options: cfile/cf32/fc32, cf64/fc64, cs32/sc32/c32, cs16/sc16/c16, cs8/sc8/c8, cu8/uc8, f32, f64, s16, s8, u8, sigmf-meta/sigmf-data. Collections are auto-detected."),
                                  QCoreApplication::translate("main", "fmt"));
    parser.addOption(formatOption);
    QCommandLineOption namespaceOption("sigmf-namespace",
        QCoreApplication::translate("main", "SigMF extension namespace to read (default: mc)."),
        QCoreApplication::translate("main", "name"));
    parser.addOption(namespaceOption);

    // Process the actual command line
    parser.process(a);

    if (parser.isSet(namespaceOption)) {
        SigMFExtension::prefix() = parser.value(namespaceOption);
        SigMFExtension::settled() = true;
    }
 
    // Check for file format override   
    if(parser.isSet(formatOption)){
        mainWin.setFormat(parser.value(formatOption));
    }

    const QStringList args = parser.positionalArguments();
    if (!args.isEmpty())
        mainWin.openFiles(args);

    if (parser.isSet(rateOption)) {
        bool ok;
        auto rate = parser.value(rateOption).toDouble(&ok);
        if(!ok) {
            fputs("ERROR: could not parse rate\n", stderr);
            return 1;
        }
        mainWin.setSampleRate(rate);
    }

    mainWin.show();
    return a.exec();
}
