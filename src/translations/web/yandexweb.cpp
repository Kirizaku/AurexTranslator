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

#include "yandexweb.h"

#include <QUrlQuery>
#include <utility>

void YandexWeb::translate(CdpBrowserTab &browser, const QString &source, const QString &target,
                          const QString &text, std::function<void(TranslationResult)> done)
{
    WebTranslatorConfig site;
    site.inputSelector = QStringLiteral("[contenteditable=\"true\"][aria-label=\"Original\"]");
    site.outputSelector = QStringLiteral("#translation");
    site.retryButtonText = QStringLiteral("Try again");
    site.reloadOnTimeout = true;
    site.reloadOnEditorError = true;
    QUrl url(QStringLiteral("https://translate.yandex.com/"));
    QUrlQuery query;
    if (source != QStringLiteral("auto"))
        query.addQueryItem(QStringLiteral("source_lang"), source);

    query.addQueryItem(QStringLiteral("target_lang"), target);
    url.setQuery(query);
    performWebTranslation(browser, url, site, {}, source, target, text, std::move(done));
}
