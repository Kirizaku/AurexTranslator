/******************************************************************************
    Copyright (C) 2025 by Daniil Nabiulin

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

#ifndef GOOGLESETTINGSDIALOG_H
#define GOOGLESETTINGSDIALOG_H

#include <QDialog>
#include <QComboBox>
#include "src/translations/api/googleendpointlanguages.h"

class GoogleSettingsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit GoogleSettingsDialog(const QString &sourceLang, const QString &targetLang, QWidget *parent = nullptr);
    ~GoogleSettingsDialog();

    QString getSourceLang() const;
    QString getTargetLang() const;

private:
    QComboBox *sourceComboBox;
    QComboBox *targetComboBox;

    const QMap<QString, QString> &languages = googleEndpointLanguages;
};

#endif // GOOGLESETTINGSDIALOG_H
