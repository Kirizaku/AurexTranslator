/******************************************************************************
    Copyright (C) 2025-2026 by Daniil Nabiulin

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

#include "translationcontroller.h"

#include "src/translations/api/googletranslateendpoint.h"
#include "src/translations/web/browser/cdpbrowsertab.h"
#include "src/translations/web/browser/cdpbrowser.h"
#include "src/engines/ollama.h"

#include <QtNetwork/QNetworkAccessManager>

TranslationController::TranslationController(QNetworkAccessManager *manager, QObject *parent)
    : QObject(parent)
    , m_googleEndpoint(new GoogleTranslateEndpoint(manager, this))
    , m_browser(new CdpBrowser(this))
    , m_ollama(new Ollama(manager, this))
{
    m_clock.start();

    m_googleEndpointPipeline.name = tr("Google");
    m_googleEndpointPipeline.minIntervalMs = 1000;
    m_googleEndpointPipeline.pauseMs = 30000;
    m_googleEndpointPipeline.maxPauseMs = 30 * 60 * 1000;
    m_googleEndpointPipeline.cacheKey = [this](const QString &text) {
        return m_googleEndpointSourceLang + QLatin1Char('|') + m_googleEndpointTargetLang + QLatin1Char('|') + text.simplified();
    };
    m_googleEndpointPipeline.send = [this](const QString &text, std::function<void(TranslationResult)> done) {
        m_googleEndpoint->translateText(text, done);
    };

    m_ollamaPipeline.name = QStringLiteral("Ollama");
    m_ollamaPipeline.send = [this](const QString &text, std::function<void(TranslationResult)> done) {
        m_ollama->generate(m_ollamaPrompt + text, m_ollamaModel, [done](QString translated) {
            done({TranslationResult::Ok, translated});
        });
    };

    const auto setupTimer = [this](Pipeline &pipeline) {
        pipeline.timer.setSingleShot(true);
        connect(&pipeline.timer, &QTimer::timeout, this, [this, &pipeline] { sendNext(pipeline); });
    };
    setupTimer(m_googleEndpointPipeline);
    setupTimer(m_ollamaPipeline);
    for (std::size_t index = 0; index < std::size(webTranslators); ++index) {
        const auto &info = webTranslators[index];
        auto &web = m_webPipelines[index];
        auto &pipeline = web.pipeline;
        pipeline.name = QString::fromLatin1(info.name);
        pipeline.minIntervalMs = 1000;
        pipeline.pauseMs = 30000;
        pipeline.maxPauseMs = 30 * 60 * 1000;
        pipeline.cacheKey = [](const QString &text) { return text; };
        auto *tab = new CdpBrowserTab(*m_browser);
        pipeline.tab = tab;
        pipeline.send = [tab, translate = info.translate, &web](const QString &text, auto done) {
            translate(*tab, web.source, web.target, text, std::move(done));
        };
        setupTimer(pipeline);
    }
}

void TranslationController::setGoogleEndpointEnabled(bool enabled)
{
    m_googleEndpointEnabled = enabled;
    if (!enabled) clearQueue(m_googleEndpointPipeline);
}

bool TranslationController::configureBrowser(const QString &browser, BrowserMode mode, const QString &directory, bool showOnCaptcha)
{
    return m_browser->configure(browser, mode, directory, showOnCaptcha);
}

bool TranslationController::configureWebTranslator(std::size_t index, bool enabled,
                                                   const QString &source, const QString &target)
{
    auto &web = m_webPipelines[index];
    if (web.enabled == enabled && web.source == source && web.target == target)
        return false;

    web.enabled = enabled;
    web.source = source;
    web.target = target;
    clearQueue(web.pipeline);
    web.pipeline.cache.clear();
    return true;
}

void TranslationController::setOllamaEnabled(bool enabled)
{
    m_ollamaEnabled = enabled;
    if (!enabled) clearQueue(m_ollamaPipeline);
}

void TranslationController::setGoogleEndpointSourceLang(const QString &lang)
{
    if (m_googleEndpointSourceLang == lang) return;
    clearQueue(m_googleEndpointPipeline);
    m_googleEndpointSourceLang = lang;
    m_googleEndpoint->setSourceLang(lang);
}

void TranslationController::setGoogleEndpointTargetLang(const QString &lang)
{
    if (m_googleEndpointTargetLang == lang) return;
    clearQueue(m_googleEndpointPipeline);
    m_googleEndpointTargetLang = lang;
    m_googleEndpoint->setTargetLang(lang);
}

void TranslationController::setOllamaUrl(const QUrl &url)
{
    m_ollama->setUrl(url);
}

void TranslationController::setOllamaModel(const QString &model)
{
    m_ollamaModel = model;
}

void TranslationController::setOllamaPrompt(const QString &prompt)
{
    m_ollamaPrompt = prompt;
}

void TranslationController::setProtectionEnabled(bool enabled)
{
    if (m_protectionEnabled == enabled) return;
    m_protectionEnabled = enabled;
    const auto reschedule = [this](Pipeline &pipeline) {
        pipeline.timer.stop();
        pipeline.pausedUntilMs = 0;
        pipeline.nextSendMs = 0;
        pipeline.failures = 0;
        schedule(pipeline);
    };
    reschedule(m_googleEndpointPipeline);
    reschedule(m_ollamaPipeline);
    for (auto &web : m_webPipelines) reschedule(web.pipeline);
}

void TranslationController::repeat(const QString &source)
{
    const auto request = m_latestRequest.value(source);
    if (!request.text.isEmpty()) translate(source, request.text, true);
}

void TranslationController::translate(const QString &source, const QString &text, bool bypassCache)
{
    if (text.isEmpty()) return;

    m_latestRequest[source] = {text, ++m_requestId};
    const bool webEnabled = std::any_of(m_webPipelines.begin(), m_webPipelines.end(),
                                        [](const auto &web) { return web.enabled; });
    emit originalReady(source, text, m_googleEndpointEnabled || m_ollamaEnabled || webEnabled);

    if (m_googleEndpointEnabled) enqueue(m_googleEndpointPipeline, source, text, bypassCache);
    if (m_ollamaEnabled) enqueue(m_ollamaPipeline, source, text, bypassCache);
    for (auto &web : m_webPipelines) {
        if (web.enabled) enqueue(web.pipeline, source, text, bypassCache);
    }
}

void TranslationController::enqueue(Pipeline &pipeline, const QString &source, const QString &text, bool bypassCache)
{
    if (!m_protectionEnabled && !pipeline.tab) {
        if (pipeline.pending.remove(source)) pipeline.order.removeAll(source);
        dispatch(pipeline, source, text, m_latestRequest.value(source).id);
        return;
    }

    if (!bypassCache && m_protectionEnabled && pipeline.cacheKey) {
        if (const QString *cached = pipeline.cache.object(pipeline.cacheKey(text))) {
            if (pipeline.pending.remove(source)) pipeline.order.removeAll(source);
            emit translationReady(source, pipeline.name, text, *cached);
            return;
        }
    }

    if (m_protectionEnabled && pipeline.pausedUntilMs > m_clock.elapsed()) {
        emit translationFailed(source, pipeline.name, text, pauseMessage(pipeline));
    }

    if (!pipeline.pending.contains(source)) pipeline.order.append(source);
    pipeline.pending[source] = m_latestRequest.value(source).id;
    schedule(pipeline);
}

void TranslationController::schedule(Pipeline &pipeline)
{
    if (pipeline.order.isEmpty() || pipeline.timer.isActive() || pipeline.inFlight) return;

    const qint64 delay = m_protectionEnabled
        ? std::max<qint64>(0, std::max(pipeline.nextSendMs, pipeline.pausedUntilMs) - m_clock.elapsed())
        : 0;
    pipeline.timer.start(static_cast<int>(delay));
}

void TranslationController::sendNext(Pipeline &pipeline)
{
    if (pipeline.order.isEmpty()) return;

    const QString source = pipeline.order.takeFirst();
    const auto pending = pipeline.pending.take(source);
    const auto current = m_latestRequest.value(source);
    if (pending == current.id) {
        pipeline.nextSendMs = m_clock.elapsed() + pipeline.minIntervalMs;
        dispatch(pipeline, source, current.text, current.id);
    }
    schedule(pipeline);
}

void TranslationController::dispatch(Pipeline &pipeline, const QString &source, const QString &text, quint64 request)
{
    pipeline.inFlight = pipeline.tab != nullptr;
    const auto generation = pipeline.generation;
    QMetaObject::Connection verification;
    if (pipeline.tab) {
        verification = connect(pipeline.tab, &CdpBrowserTab::verificationRequired, this,
                               [this, &pipeline, source, text, request, generation] {
            if (pipeline.generation == generation && m_latestRequest.value(source).id == request)
                emit verificationRequired(source, pipeline.name, text, tr("Complete the CAPTCHA in the browser to continue."));
        });
    }
    pipeline.send(text, [this, &pipeline, source, text, request, generation, verification](TranslationResult result) {
        disconnect(verification);
        pipeline.inFlight = false;
        if (pipeline.generation == generation) {
            // A limit applies to the whole service even if newer text has arrived
            if (m_protectionEnabled && result.status == TranslationResult::RateLimited) {
                const auto backoff = qint64(pipeline.pauseMs) << std::min(pipeline.failures, 6);
                ++pipeline.failures;
                pipeline.pausedUntilMs = m_clock.elapsed() + std::min<qint64>(pipeline.maxPauseMs, backoff);
                pipeline.timer.stop();
            }
            if (m_latestRequest.value(source).id == request)
                finish(pipeline, source, text, result);
        }
        schedule(pipeline);
    });
}

void TranslationController::finish(Pipeline &pipeline, const QString &source, const QString &text, const TranslationResult &result)
{
    QString translated = result.text;

    switch (result.status) {
        case TranslationResult::Ok: {
            pipeline.failures = 0;
            if (pipeline.cacheKey) pipeline.cache.insert(pipeline.cacheKey(text), new QString(result.text));
            break;
        }
        case TranslationResult::RateLimited: {
            if (m_protectionEnabled) {
                translated = pauseMessage(pipeline);
            } else {
                translated = tr("Translation failed: %1 is limiting requests").arg(pipeline.name);
            }
            break;
        }
        case TranslationResult::Error: {
            translated = tr("Translation failed: %1").arg(result.text);
            break;
        }
    }

    if (result.status == TranslationResult::Ok)
        emit translationReady(source, pipeline.name, text, translated);
    else
        emit translationFailed(source, pipeline.name, text, translated);
}

void TranslationController::clearQueue(Pipeline &pipeline)
{
    ++pipeline.generation;
    pipeline.pending.clear();
    pipeline.order.clear();
    pipeline.timer.stop();
    pipeline.nextSendMs = 0;
    pipeline.pausedUntilMs = 0;
    pipeline.failures = 0;
}

QString TranslationController::pauseMessage(const Pipeline &pipeline) const
{
    const int seconds = static_cast<int>(std::max<qint64>(0, pipeline.pausedUntilMs - m_clock.elapsed() + 999) / 1000);
    const QString wait = seconds < 60 ? tr("%1 s").arg(seconds) : tr("%1 min").arg((seconds + 59) / 60);
    return tr("%1 reported a request limit. Requests paused for %2.").arg(pipeline.name, wait);
}
