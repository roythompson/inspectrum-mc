/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#pragma once

#include <QDialog>
#include <QString>

class QLineEdit;
class QPlainTextEdit;

// Asks for the label and notes of an annotation drawn on the spectrogram.
class AnnotationDialog : public QDialog
{
    Q_OBJECT

public:
    AnnotationDialog(const QString &title, const QString &label, const QString &notes,
                     QWidget *parent);
    QString label() const;
    QString notes() const;

private:
    QLineEdit *labelEdit;
    QPlainTextEdit *notesEdit;
};
