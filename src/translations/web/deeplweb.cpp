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

#include "deeplweb.h"
#include "browser/cdpbrowsertab.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

#include <utility>

namespace {

const auto translatorUrl = QStringLiteral("https://www.deepl.com/en/translator");

const char translationScript[] = R"JS(
(async ([source, target, text]) => {
    const byId = id => document.querySelector('[data-testid="' + id + '"]');
    const sleep = () => new Promise(resolve => setTimeout(resolve, 100));
    const challenge = () => document.querySelector('#challenge-widget, #challenge-running')?.getClientRects().length;
    const consent = () => document.querySelector('#usercentrics-root')?.shadowRoot ?.querySelector('#uc-cmp-footer button[data-action-type=accept]');
    const until = async (read, timeout, failure) => {
        const deadline = Date.now() + timeout;
        do {
            if (challenge()) throw 'verification';
            const value = read();
            if (value) return value;
            await sleep();
        } while (Date.now() < deadline);
        if (consent()?.getClientRects().length) throw 'consent';
        throw failure;
    };
    const sourceInput = () => byId('translator-source-input') ?.querySelector('[role="textbox"], textarea, [contenteditable="true"]');
    const output = () => {
        const widget = document.querySelector('d-textarea[aria-labelledby="translation-target-heading"]') ?? byId('translator-target-input');
        const editor = widget?.querySelector('textarea, [role="textbox"], [contenteditable]');
        return (widget?.value || editor?.value || editor?.innerText || '').trim();
    };
    const selectInput = input => {
        input.focus();
        if (typeof input.select === 'function')
            input.select();
        else
            getSelection().selectAllChildren(input);
    };
    const normalize = (language, side) => {
        const code = language.toLowerCase();
        if (code === 'ru-ru') return 'ru';
        if (side === 'source' && (code === 'en-us' || code === 'en-gb')) return 'en';
        return code;
    };
    const chooseLanguage = async (side, language) => {
        const code = normalize(language, side);
        const languageButton = () => byId('translator-' + side + '-lang-btn');
        const languageSelected = () => {
            if (code === 'auto') {
                const label = byId('translator-source-lang')?.textContent.trim();
                return label === 'Detect language' || (label && languageButton()?.innerText.includes('(detected)'));
            }
            const currentLanguage = byId('translator-' + side + '-input')?.getAttribute('lang') ?? '';
            return normalize(currentLanguage, side) === code;
        };
        await until(() => languageButton() && (side === 'source' || byId('translator-target-input')?.getAttribute('lang')), 8000, side);
        if (languageSelected()) return;
        let nextClick = 0;
        const option = await until(() => {
            if (languageSelected()) return true;
            const rejectCookies = byId('cookie-banner-strict-accept-selected');
            if (rejectCookies?.textContent.trim() === 'Reject') rejectCookies.click();
            const button = languageButton();
            if (!button) return null;
            if (button.getAttribute('aria-expanded') !== 'true') {
                if (Date.now() >= nextClick) {
                    button.click();
                    nextClick = Date.now() + 700;
                }
                return null;
            }
            const selector = '[data-testid="translator-lang-option-' + code + '" i]';
            return [...document.querySelectorAll(selector)].find(element => element.getClientRects().length);
        }, 12000, side);
        if (option !== true) option.click();
        await until(languageSelected, 6000, side);
        if (languageButton()?.getAttribute('aria-expanded') === 'true')
            languageButton().click();
    };

    try {
        const previousInput = await until(sourceInput, 10000, 'editor');
        if (previousInput.value || previousInput.textContent) {
            selectInput(previousInput);
            document.execCommand('delete');
        }
        await until(() => !output(), 2500, 'clear');
        await chooseLanguage('source', source);
        await chooseLanguage('target', target);

        const input = await until(sourceInput, 2500, 'editor');
        selectInput(input);
        if (!document.execCommand('insertText', false, text))
            return {error: 'input'};

        let previous = '';
        let lastChange = 0;
        const translated = await until(() => {
            const value = output();
            if (value !== previous) {
                previous = value;
                lastChange = Date.now();
            }
            return value && !value.includes('[...]') && Date.now() - lastChange >= 500 ? value : null;
        }, 12000, 'result');
        return {text: translated};
    } catch (error) {
        return {error: typeof error === 'string' ? error : 'editor'};
    }
})
)JS";

} // namespace

QString DeepLWeb::normalizeLanguage(QString code, bool source)
{
    if (code == QStringLiteral("ru-ru"))
        return QStringLiteral("ru");
    if (source && (code == QStringLiteral("en-us") || code == QStringLiteral("en-gb")))
        return QStringLiteral("en");

    return code;
}

void DeepLWeb::translate(CdpBrowserTab &browser, const QString &source, const QString &target,
                         const QString &text, std::function<void(TranslationResult)> done)
{
    const QString from = normalizeLanguage(source.toLower(), true);
    static const QRegularExpression language(QStringLiteral("^[a-zA-Z]{2,3}(?:-[a-zA-Z0-9]{2,8})*$"));
    if ((from != QStringLiteral("auto") && !language.match(from).hasMatch())
        || !language.match(target).hasMatch()) {
        done({TranslationResult::Error, QCoreApplication::translate("DeepLWeb", "Check the DeepL source and target language codes")});
        return;
    }
    const auto args = QJsonDocument(QJsonArray{from, target, text}).toJson(QJsonDocument::Compact);
    const QString expression = QStringLiteral("location.origin === 'https://www.deepl.com' ? ")
                             + QString::fromUtf8(translationScript) + QLatin1Char('(')
                             + QString::fromUtf8(args) + QStringLiteral(") : ({error: 'page'})");
    browser.evaluate(QUrl(translatorUrl), expression, [from, target, done = std::move(done)](const QJsonObject &value, const QString &browserError) {
        if (!browserError.isEmpty()) {
            done({TranslationResult::Error, browserError});
            return;
        }
        const QString text = value.value(QStringLiteral("text")).toString();
        if (!text.isEmpty()) {
            done({TranslationResult::Ok, text});
            return;
        }

        const QString error = value.value(QStringLiteral("error")).toString();
        QString message;
        if (error == QStringLiteral("source"))
            message = QCoreApplication::translate("DeepLWeb", "Could not select the DeepL source language (%1)").arg(from);
        else if (error == QStringLiteral("target"))
            message = QCoreApplication::translate("DeepLWeb", "Could not select the DeepL target language (%1)").arg(target);
        else if (error == QStringLiteral("verification"))
            message = QCoreApplication::translate("DeepLWeb", "Enable “Show browser when CAPTCHA is required” in the web translator settings and retry.");
        else if (error == QStringLiteral("consent"))
            message = QCoreApplication::translate("DeepLWeb", "Select Visible mode and choose your cookie preferences in DeepL.");
        else if (error == QStringLiteral("editor"))
            message = QCoreApplication::translate("DeepLWeb", "The DeepL translation field did not load");
        else if (error == QStringLiteral("input") || error == QStringLiteral("clear"))
            message = QCoreApplication::translate("DeepLWeb", "Could not enter text into the DeepL translation field");
        else if (error == QStringLiteral("result"))
            message = QCoreApplication::translate("DeepLWeb", "DeepL received the text but did not return a translation");
        else if (error == QStringLiteral("page")) {
            message = QCoreApplication::translate("DeepLWeb", "The browser is no longer on the DeepL website");
        } else
            message = QCoreApplication::translate("DeepLWeb", "Could not read the translation from DeepL Web");

        done({TranslationResult::Error, message});
    });
}
