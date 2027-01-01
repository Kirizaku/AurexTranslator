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

#include "bingweb.h"

#include <utility>

void BingWeb::translate(CdpBrowserTab &browser, const QString &source, const QString &target,
                        const QString &text, std::function<void(TranslationResult)> done)
{
    WebTranslatorConfig site;
    site.inputSelector = QStringLiteral("#tta_input_ta");
    site.outputSelector = QStringLiteral("#tta_output_ta");
    site.outputMode = QStringLiteral("innerText");
    site.sourceSelector = QStringLiteral("#tta_srcsl");
    site.targetSelector = QStringLiteral("#tta_tgtsl");
    site.autoSourceCode = QStringLiteral("auto-detect");
    site.rateLimitSelector = QStringLiteral("#tta_QE");
    site.rateLimitText = QStringLiteral("exceeded the amount of allowed translations");
    site.reloadOnTimeout = true;
    performWebTranslation(browser, QUrl(QStringLiteral("https://www.bing.com/translator")), site, {},
                          source, target, text, std::move(done));
}
