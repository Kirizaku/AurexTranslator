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

#ifndef WEBTRANSLATOR_H
#define WEBTRANSLATOR_H

#include <QString>
#include <QUrl>

#include <functional>

#include "../translationresult.h"
#include "browser/cdpbrowsertab.h"
#include "webtranslatorlanguage.h"

struct WebTranslatorConfig {
    QString inputSelector;
    QString outputSelector;
    QString outputMode = QStringLiteral("text");
    QString sourceSelector;
    QString targetSelector;
    QString autoSourceCode;
    QString modelSelector;
    QString retryButtonText;
    QString rateLimitSelector;
    QString rateLimitText;
    bool verifyInput = true;
    int resultTimeoutMs = 15500;
    int settleMs = 400;
    bool reloadOnTimeout = false;
    bool reloadOnEditorError = false;
};

void performWebTranslation(CdpBrowserTab &browser, const QUrl &url, const WebTranslatorConfig &site,
                           const QString &navigationProbe, const QString &source,
                           const QString &target, const QString &text,
                           std::function<void(TranslationResult)> done);

#endif
