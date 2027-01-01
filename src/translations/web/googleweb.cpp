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

#include "googleweb.h"

#include <QUrlQuery>
#include <utility>

void GoogleWeb::translate(CdpBrowserTab &browser, const QString &source, const QString &target,
                          const QString &text, std::function<void(TranslationResult)> done)
{
    WebTranslatorConfig site;
    site.inputSelector = QStringLiteral("textarea[aria-label=\"Source text\"], textarea[jsname=\"BJE2fc\"]");
    site.outputSelector = QStringLiteral("span[jsname=\"W297wb\"]");
    site.modelSelector = QStringLiteral("[aria-label=\"Text translation model\"]");
    site.resultTimeoutMs = 30000;
    QUrl url(QStringLiteral("https://translate.google.com/"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("hl"), QStringLiteral("en"));
    query.addQueryItem(QStringLiteral("sl"), source);
    query.addQueryItem(QStringLiteral("tl"), target);
    query.addQueryItem(QStringLiteral("op"), QStringLiteral("translate"));
    url.setQuery(query);
    const QString probe = QStringLiteral(
        "(() => { if (location.origin === 'https://consent.google.com') { "
        "[...document.querySelectorAll('button')].find(button => "
        "button.innerText.trim() === 'Reject all')?.click(); } return location.origin; })()");
    performWebTranslation(browser, url, site, probe, source, target, text, std::move(done));
}
