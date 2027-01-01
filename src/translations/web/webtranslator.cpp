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

#include "webtranslator.h"
#include "browser/cdpbrowsertab.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>

#include <utility>

namespace {

const char translationScript[] = R"JS(
(async ([source, target, prepare, text, site]) => {
    const pollMs = 120;
    const editorTimeout = 10000;
    const sleep = () => new Promise(resolve => setTimeout(resolve, pollMs));
    const wait = async (read, timeout) => {
        const deadline = Date.now() + timeout;
        do {
            if (location.pathname.startsWith('/showcaptcha') ||
                document.querySelector('#challenge-widget, #challenge-running')?.getClientRects().length)
                throw 'verification';
            const value = read();
            if (value) return value;
            await sleep();
        } while (Date.now() < deadline);
        return null;
    };
    const inputSelector = site.inputSelector;
    const readOutput = () => {
        const nodes = [...document.querySelectorAll(site.outputSelector)];
        if (site.outputMode === 'value') return nodes.map(node => node.value).join('').trim();
        if (site.outputMode === 'innerText') return nodes.map(node => node.innerText).join('').trim();
        return nodes.map(node => node.textContent).join('').trim();
    };
    const inputText = input => input instanceof HTMLTextAreaElement || input instanceof HTMLInputElement
        ? input.value : input.textContent;
    const normalize = value => value.replace(/\s+/gu, ' ').trim();
    const inputMatches = () => {
        const input = document.querySelector(inputSelector);
        return input && normalize(inputText(input)) === normalize(text);
    };

    try {
        if (prepare && site.sourceSelector) {
            const from = await wait(() => document.readyState === 'complete' &&
                document.querySelector(site.targetSelector) && document.querySelector(site.sourceSelector), editorTimeout);
            const to = document.querySelector(site.targetSelector);
            if (!from || !to) return {error: 'editor'};
            const choose = (select, code) => {
                if (![...select.options].some(option => option.value === code)) return false;
                if (select.value !== code) {
                    select.value = code;
                    select.dispatchEvent(new Event('change', {bubbles: true}));
                }
                return true;
            };
            if (!choose(from, source === 'auto' ? site.autoSourceCode : source) || !choose(to, target))
                return {error: 'language'};
        }

        if (prepare) {
            const input = await wait(() => {
                if (site.modelSelector && document.readyState !== 'complete') {
                    const model = document.querySelector(site.modelSelector);
                    if (!model || !model.innerText.trim() || model.innerText.includes('Loading')) return null;
                }
                return document.querySelector(inputSelector);
            }, site.modelSelector ? 22000 : editorTimeout);
            if (!input) return {error: 'editor'};
            const select = () => {
                input.focus();
                if (input instanceof HTMLTextAreaElement || input instanceof HTMLInputElement)
                    input.select();
                else
                    getSelection().selectAllChildren(input);
            };
            select();
            if (inputText(input)) document.execCommand('delete');
            if (!await wait(() => !readOutput(), 4500)) return {error: 'clear'};
            select();
            return {ready: true};
        }

        if (site.verifyInput && !await wait(inputMatches, 2500)) {
            await wait(() => document.readyState === 'complete', 8500);
            return {retryInput: true, error: 'input'};
        }
        let nextErrorCheck = Date.now() + 1200;
        let previous = '';
        let lastChange = 0;
        const translated = await wait(() => {
            if (site.verifyInput && !inputMatches()) throw 'retryInput';
            const output = readOutput();
            if (!output && site.retryButtonText && Date.now() >= nextErrorCheck) {
                nextErrorCheck = Date.now() + 600;
                const retry = [...document.querySelectorAll('button')].find(button =>
                    button.textContent.trim() === site.retryButtonText && button.getClientRects().length);
                if (retry) throw 'siteError';
            }
            if (output !== previous) {
                lastChange = Date.now();
                previous = output;
            }
            return output && !/^(?:\.{3}|…)$/u.test(output) && Date.now() - lastChange >= site.settleMs ? output : null;
        }, site.resultTimeout);
        if (translated) return {text: translated};

        // Bing keeps its quota warning in the DOM even on successful requests
        const limit = site.rateLimitSelector && document.querySelector(site.rateLimitSelector);
        if (!readOutput() && limit && site.rateLimitText &&
            limit.checkVisibility({checkOpacity: true, checkVisibilityCSS: true}) &&
            normalize(limit.innerText).toLowerCase().includes(site.rateLimitText.toLowerCase()))
            return {error: 'rateLimit'};
        return {error: 'result'};
    } catch (error) {
        if (error === 'siteError') return {error};
        if (error === 'retryInput') return {retryInput: true, error: 'input'};
        return {error: error === 'verification' ? error : 'editor'};
    }
})
)JS";

QString messageForError(const QString &error)
{
    if (error == QStringLiteral("verification"))
        return QCoreApplication::translate("WebTranslator", "Enable “Show browser when CAPTCHA is required” in the web translator settings and retry.");
    if (error == QStringLiteral("language"))
        return QCoreApplication::translate("WebTranslator", "This website does not support the selected language pair");
    if (error == QStringLiteral("input") || error == QStringLiteral("clear"))
        return QCoreApplication::translate("WebTranslator", "Could not enter text into the website");
    if (error == QStringLiteral("result") || error == QStringLiteral("siteError"))
        return QCoreApplication::translate("WebTranslator", "The website did not return a translation");

    return QCoreApplication::translate("WebTranslator", "The input and translation fields did not load");
}

} // namespace

void performWebTranslation(CdpBrowserTab &browser, const QUrl &url, const WebTranslatorConfig &config,
                           const QString &navigationProbe, const QString &source,
                           const QString &target, const QString &text,
                           std::function<void(TranslationResult)> done)
{
    const QJsonObject site{
        {"inputSelector", config.inputSelector},
        {"outputSelector", config.outputSelector},
        {"outputMode", config.outputMode},
        {"sourceSelector", config.sourceSelector},
        {"targetSelector", config.targetSelector},
        {"autoSourceCode", config.autoSourceCode},
        {"modelSelector", config.modelSelector},
        {"retryButtonText", config.retryButtonText},
        {"rateLimitSelector", config.rateLimitSelector},
        {"rateLimitText", config.rateLimitText},
        {"verifyInput", config.verifyInput},
        {"settleMs", config.settleMs},
        {"resultTimeout", config.resultTimeoutMs}
    };
    const auto expression = [&](bool prepare) {
        const auto args = QJsonDocument(QJsonArray{source, target, prepare, prepare ? QString{} : text, site}).toJson(QJsonDocument::Compact);
        return QStringLiteral("location.origin === '%1' ? ")
                .arg(url.adjusted(QUrl::RemovePath | QUrl::RemoveQuery).toString())
                + QString::fromUtf8(translationScript) + QLatin1Char('(') + QString::fromUtf8(args)
                + QStringLiteral(") : ({error: 'editor'})");
    };
    browser.evaluateWithInput(url, expression(true), text, expression(false),
                             [done = std::move(done)](const QJsonObject &value, const QString &browserError) {
        const QString result = value.value(QStringLiteral("text")).toString();
        if (!result.isEmpty()) {
            done({TranslationResult::Ok, result});
            return;
        }
        const QString error = value.value(QStringLiteral("error")).toString();
        if (error == QStringLiteral("rateLimit")) {
            done({TranslationResult::RateLimited, {}});
            return;
        }
        done({TranslationResult::Error, browserError.isEmpty() ? messageForError(error) : browserError});
    }, navigationProbe, [timeout = config.reloadOnTimeout, editor = config.reloadOnEditorError](const QJsonObject &value) {
        using Recovery = CdpBrowserTab::Recovery;
        const QString error = value.value("error").toString();
        if (error == "rateLimit" || error == "siteError") return Recovery::Invalidate;
        if (timeout && error == "result") return Recovery::Reload;
        const bool retryInput = value.value("retryInput").toBool();
        if (editor && (value.isEmpty() || error == "editor" || error == "clear" || retryInput))
            return Recovery::Reload;
        return retryInput ? Recovery::RetryInput : Recovery::None;
    });
}
