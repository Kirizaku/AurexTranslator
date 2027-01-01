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

#ifndef TRANSLATIONCONTROLLER_H
#define TRANSLATIONCONTROLLER_H

#include <QObject>
#include <QUrl>
#include <QHash>
#include <QCache>
#include <QStringList>
#include <QTimer>
#include <QElapsedTimer>

#include "src/translations/translationresult.h"
#include "src/translations/web/browser/browsermode.h"
#include "src/translations/web/webtranslatorregistry.h"

#include <array>

class QNetworkAccessManager;
class GoogleTranslateEndpoint;
class CdpBrowser;
class Ollama;

class TranslationController : public QObject
{
    Q_OBJECT

public:
    explicit TranslationController(QNetworkAccessManager *manager, QObject *parent = nullptr);

    // Translator enable/disable
    void setGoogleEndpointEnabled(bool enabled);
    bool configureBrowser(const QString &browser, BrowserMode mode, const QString &directory, bool showOnCaptcha = true);
    bool configureWebTranslator(std::size_t index, bool enabled, const QString &source, const QString &target);
    void setOllamaEnabled(bool enabled);

    // Queue, rate limit pause and cache
    void setProtectionEnabled(bool enabled);
    void repeat(const QString &source);

    // Google settings
    void setGoogleEndpointSourceLang(const QString &lang);
    void setGoogleEndpointTargetLang(const QString &lang);

    // Ollama settings
    void setOllamaUrl(const QUrl &url);
    void setOllamaModel(const QString &model);
    void setOllamaPrompt(const QString &prompt);

public slots:
    void translate(const QString &source, const QString &text, bool bypassCache = false);

signals:
    void verificationRequired(const QString &source, const QString &translatorName,
                              const QString &original, const QString &message);
    void translationFailed(const QString &source,
                           const QString &translatorName,
                           const QString &original,
                           const QString &message);

    void originalReady(const QString &source,
                       const QString &original,
                       bool translationPending);

    void translationReady(const QString &source,
                          const QString &translatorName,
                          const QString &original,
                          const QString &translated);

private:
    struct Request { QString text; quint64 id = 0; };

    struct Pipeline {
        QString name;
        int minIntervalMs = 0;
        int pauseMs = 0;
        int maxPauseMs = 0;
        std::function<QString(const QString &)> cacheKey;
        std::function<void(const QString &, std::function<void(TranslationResult)>)> send;

        QCache<QString, QString> cache{200};
        QHash<QString, quint64> pending;
        QStringList order;
        QTimer timer;
        qint64 nextSendMs = 0;
        qint64 pausedUntilMs = 0;
        int failures = 0;
        CdpBrowserTab *tab = nullptr;
        bool inFlight = false;
        quint64 generation = 0;
    };

    void enqueue(Pipeline &pipeline, const QString &source, const QString &text, bool bypassCache);
    void schedule(Pipeline &pipeline);
    void sendNext(Pipeline &pipeline);
    void dispatch(Pipeline &pipeline, const QString &source, const QString &text, quint64 request);
    void finish(Pipeline &pipeline, const QString &source, const QString &text, const TranslationResult &result);
    void clearQueue(Pipeline &pipeline);
    QString pauseMessage(const Pipeline &pipeline) const;

    QHash<QString, Request> m_latestRequest;
    quint64 m_requestId = 0;
    QElapsedTimer m_clock;
    bool m_protectionEnabled = true;

    GoogleTranslateEndpoint *m_googleEndpoint = nullptr;
    bool m_googleEndpointEnabled = false;
    QString m_googleEndpointSourceLang;
    QString m_googleEndpointTargetLang;
    Pipeline m_googleEndpointPipeline;

    struct WebPipeline {
        Pipeline pipeline;
        bool enabled = false;
        QString source;
        QString target;
    };
    CdpBrowser *m_browser;
    std::array<WebPipeline, std::size(webTranslators)> m_webPipelines;

    Ollama *m_ollama = nullptr;
    bool m_ollamaEnabled = false;
    QString m_ollamaModel;
    QString m_ollamaPrompt;
    Pipeline m_ollamaPipeline;
};

#endif // TRANSLATIONCONTROLLER_H
