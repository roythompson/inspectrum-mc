/*
 * Copyright (C) 2026, Roy Thompson
 *
 * This file is part of inspectrum and is distributed under GPL-3.0-or-later.
 */

#include "annotationdialog.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

AnnotationDialog::AnnotationDialog(const QString &title, const QString &initialLabel,
                                   const QString &initialNotes, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(title);
    labelEdit = new QLineEdit(initialLabel, this);
    labelEdit->setObjectName(QStringLiteral("annotationLabelEdit"));
    notesEdit = new QPlainTextEdit(initialNotes, this);
    notesEdit->setObjectName(QStringLiteral("annotationNotesEdit"));
    notesEdit->setTabChangesFocus(true);

    auto *form = new QFormLayout;
    form->addRow(tr("Label:"), labelEdit);
    form->addRow(tr("Notes:"), notesEdit);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    QPushButton *ok = buttons->button(QDialogButtonBox::Ok);
    const auto updateOk = [this, ok]() { ok->setEnabled(!label().isEmpty()); };
    connect(labelEdit, &QLineEdit::textChanged, this, updateOk);
    updateOk();
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(buttons);
    resize(420, 240);
}

QString AnnotationDialog::label() const
{
    return labelEdit->text().trimmed();
}

QString AnnotationDialog::notes() const
{
    return notesEdit->toPlainText().trimmed();
}
