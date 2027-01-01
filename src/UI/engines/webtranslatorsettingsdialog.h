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

#ifndef WEBTRANSLATORSETTINGSDIALOG_H
#define WEBTRANSLATORSETTINGSDIALOG_H

#include <QDialog>
#include <QString>

#include "src/translations/web/browser/browsermode.h"
#include "src/translations/web/webtranslatorregistry.h"

class QCheckBox;
class QComboBox;
class QLineEdit;

class WebTranslatorSettingsDialog : public QDialog
{
    Q_OBJECT

public:
    WebTranslatorSettingsDialog(const WebTranslatorInfo &provider,
                                const QString &browser, const QString &profileDirectory,
                                BrowserMode mode, bool showOnCaptcha, const QString &sourceLanguage,
                                const QString &targetLanguage, QWidget *parent = nullptr);

    static QString appProfilePath();
    QString browser() const;
    QString profileDirectory() const;
    BrowserMode browserMode() const;
    bool showOnCaptcha() const;
    QString sourceLanguage() const;
    QString targetLanguage() const;

private:
    QComboBox *m_browser = nullptr;
    QLineEdit *m_profileDirectory = nullptr;
    QComboBox *m_browserMode = nullptr;
    QCheckBox *m_showOnCaptcha = nullptr;
    QComboBox *m_sourceLanguage = nullptr;
    QComboBox *m_targetLanguage = nullptr;
};

#endif
