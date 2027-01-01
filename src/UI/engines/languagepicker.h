/******************************************************************************
    Copyright (C) 2026 by Daniil Nabiulin

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
******************************************************************************/

#pragma once

#include <QComboBox>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>

namespace LanguagePicker {

inline QComboBox *create(QWidget *parent, const QString &placeholder)
{
    auto *picker = new QComboBox(parent);
    picker->setEditable(true);
    picker->setInsertPolicy(QComboBox::NoInsert);
    picker->completer()->setCaseSensitivity(Qt::CaseInsensitive);
    picker->completer()->setFilterMode(Qt::MatchContains);
    picker->lineEdit()->setPlaceholderText(placeholder);
    return picker;
}

inline QString code(const QComboBox *picker)
{
    const QString text = picker->currentText().trimmed();
    int index = picker->findText(text, Qt::MatchFixedString);
    if (index < 0 && !text.isEmpty())
        index = picker->findData(text, Qt::UserRole, Qt::MatchFixedString);

    return picker->itemData(index).toString();
}

inline void validateSelection(QComboBox *source, QComboBox *target, QDialogButtonBox *buttons)
{
    const auto validate = [source, target, buttons] {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!code(source).isEmpty() && !code(target).isEmpty());
    };
    QObject::connect(source, &QComboBox::currentTextChanged, buttons, validate);
    QObject::connect(target, &QComboBox::currentTextChanged, buttons, validate);
    validate();
}

} // namespace LanguagePicker
