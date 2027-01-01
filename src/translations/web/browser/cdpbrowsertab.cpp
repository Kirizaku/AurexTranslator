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

#include "cdpbrowsertab.h"
#include "cdpbrowser.h"

#include <utility>

CdpBrowserTab::CdpBrowserTab(CdpBrowser &browser)
    : QObject(&browser), m_browser(browser)
{
    m_deadline.setSingleShot(true);
    connect(&m_deadline, &QTimer::timeout, this, [this] { fail(m_timeoutMessage); });
    connect(&browser, &CdpBrowser::response, this, &CdpBrowserTab::receiveMessage);
    connect(&browser, &CdpBrowser::connected, this, [this] {
        if (std::exchange(m_waiting, false)) openPage();
    });
    connect(&browser, &CdpBrowser::reset, this, [this](const QString &error) {
        m_session.clear();
        m_target.clear();
        m_loadedUrl = QUrl{};
        m_command = {};
        m_commandId = 0;
        m_deadline.stop();
        m_waiting = false;
        if (!m_done) return;
        if (!error.isEmpty()) {
            fail(error);
            return;
        }
        // A visible restart for verification replaces all browser sessions
        m_expression = m_prepare;
        m_waiting = true;
    });
}

void CdpBrowserTab::evaluate(const QUrl &url, const QString &expression, Evaluation callback)
{
    evaluateWithInput(url, expression, {}, {}, std::move(callback));
}

void CdpBrowserTab::evaluateWithInput(const QUrl &url, const QString &prepare, const QString &text,
                                      const QString &readResult, Evaluation callback,
                                      const QString &navigationProbe, RecoveryPolicy recovery)
{
    if (m_done) {
        callback({}, tr("The translator tab stopped responding"));
        return;
    }

    m_url = url;
    m_expression = m_prepare = prepare;
    m_input = text;
    m_tabRetried = false;
    m_inputRetried = false;
    m_readResult = readResult;
    m_navigationProbe = navigationProbe;
    m_done = std::move(callback);
    m_recovery = std::move(recovery);

    if (!m_browser.isConnected()) {
        m_waiting = true;
        m_browser.ensureStarted();
    } else if (m_session.isEmpty()) {
        openPage();
    } else if (m_loadedUrl != m_url) {
        navigate();
    } else {
        evaluatePage();
    }
}

void CdpBrowserTab::openPage()
{
    m_timeoutMessage = tr("The browser did not open the translator tab");
    m_deadline.start(10000);
    sendCommand(QStringLiteral("Target.createTarget"),
                {{"url", "about:blank"}, {"background", m_browser.backgroundTabs() && !m_verifying}},
                [this](const QJsonObject &target) {
        m_target = target.value("targetId").toString();
        sendCommand(QStringLiteral("Target.attachToTarget"),
                    {{"targetId", m_target}, {"flatten", true}}, [this](const QJsonObject &session) {
            m_session = session.value("sessionId").toString();
            sendCommand(QStringLiteral("Emulation.setFocusEmulationEnabled"), {{"enabled", true}},
                        [this](const QJsonObject &) {
                if (m_browser.takeStartupMinimize())
                    setWindowState(QStringLiteral("minimized"), [this] { navigate(); });
                else
                    navigate();
            }, true);
        });
    });
}

void CdpBrowserTab::navigate()
{
    m_timeoutMessage = tr("The translator website did not load");
    m_deadline.start(20000);
    sendCommand(QStringLiteral("Page.navigate"), {{QStringLiteral("url"), m_url.toString()}}, [this](const QJsonObject &navigation) {
        const QString error = navigation.value(QStringLiteral("errorText")).toString();
        if (error.isEmpty())
            waitForPage();
        else
            fail(tr("Could not open the translator in the browser (%1)").arg(error));
    }, true);
}

void CdpBrowserTab::waitForPage()
{
    const QString inspectPage = m_navigationProbe.isEmpty() ? QStringLiteral("location.origin") : m_navigationProbe;
    sendCommand(QStringLiteral("Runtime.evaluate"),
                {{QStringLiteral("expression"), inspectPage},
                 {QStringLiteral("returnByValue"), true}}, [this](const QJsonObject &location) {
        if (location.value(QStringLiteral("result")).toObject().value(QStringLiteral("value"))
        == m_url.adjusted(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment).toString()) {
            m_loadedUrl = m_url;
            if (m_verifying) {
                waitForVerification();
            }
            else {
                evaluatePage();
            }
            return;
        }
        const int request = m_commandId;
        QTimer::singleShot(150, this, [this, request] {
            if (m_done && request == m_commandId)
                waitForPage();
        });
    }, true);
}

void CdpBrowserTab::sendCommand(const QString &method, const QJsonObject &params,
                                CommandCallback callback, bool pageCommand)
{
    QJsonObject message{{QStringLiteral("method"), method}, {QStringLiteral("params"), params}};
    if (pageCommand)
        message.insert(QStringLiteral("sessionId"), m_session);

    m_windowCommand = method.startsWith(QStringLiteral("Browser."));
    m_command = std::move(callback);
    m_commandId = m_browser.send(std::move(message));
}

void CdpBrowserTab::recoverTab()
{
    m_target.clear();
    m_loadedUrl = QUrl{};
    m_session.clear();
    m_command = {};
    m_commandId = 0;
    if (!m_tabRetried && !m_verifying) {
        m_tabRetried = true;
        m_expression = m_prepare;
        openPage();
        return;
    }
    fail(tr("The translator tab was closed"));
}

void CdpBrowserTab::receiveMessage(const QJsonObject &response)
{
    if (response.value("method") == "Target.detachedFromTarget") {
        if (!m_session.isEmpty() && response.value("params").toObject().value("sessionId") == m_session) {
            if (m_done) recoverTab();
            else m_session.clear();
        }
        return;
    }
    if (response.value(QStringLiteral("id")).toInt(-1) != m_commandId || !m_command)
        return;

    auto callback = std::exchange(m_command, {});
    // Window management is optional on some platforms. Keep the translation result
    if (!m_windowCommand && response.contains(QStringLiteral("error"))) {
        const QString reason = response.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString();
        if (!m_session.isEmpty() && (reason.contains(QStringLiteral("Session with given id not found"))
                                 || reason.contains(QStringLiteral("Target closed")))) {
            recoverTab();
            return;
        }
        fail(tr("The browser could not complete the requested action"));
        return;
    }
    callback(response.value(QStringLiteral("result")).toObject());
}

void CdpBrowserTab::evaluatePage()
{
    m_timeoutMessage = tr("The translator tab stopped responding");
    m_deadline.start(65000);
    evaluateExpression();
}

void CdpBrowserTab::setWindowState(const QString &state, std::function<void()> next)
{
    sendCommand(QStringLiteral("Browser.getWindowForTarget"),
                {{QStringLiteral("targetId"), m_target}},
                [this, state, next = std::move(next)](const QJsonObject &window) {
        const auto current = window.value("bounds").toObject().value("windowState").toString();
        const bool restoring = state == "normal";
        if (!window.contains("windowId") || current == state || (restoring && current != "minimized")) {
            next();
            return;
        }
        if (restoring) m_browser.windowRestored();
        sendCommand(QStringLiteral("Browser.setWindowBounds"),
                    {{"windowId", window.value("windowId")}, {"bounds", QJsonObject{{"windowState", state}}}},
                    [next](const QJsonObject &) { next(); });
    });
}

void CdpBrowserTab::requestVerification()
{
    m_verifying = true;
    m_browser.beginVerification();
    emit verificationRequired();
    if (m_browser.headless())
        m_browser.showForVerification();
    else if (m_browser.showOnCaptcha())
        setWindowState(QStringLiteral("normal"), [this] { waitForVerification(); });
    else
        waitForVerification();
}

void CdpBrowserTab::waitForVerification()
{
    m_timeoutMessage = tr("Browser verification timed out");
    m_deadline.start(180000);
    const auto startPolling = [this](const QJsonObject &) {
        const QString probe = QStringLiteral(R"JS(
            location.origin === '%1' && document.readyState === 'complete' &&
            !location.pathname.startsWith('/showcaptcha') &&
            !document.querySelector('#challenge-widget, #challenge-running')?.getClientRects().length &&
            !!document.querySelector('textarea, [contenteditable="true"]')
        )JS").arg(m_url.adjusted(QUrl::RemovePath | QUrl::RemoveQuery).toString());
        auto poll = [this, probe](auto self) -> void {
            sendCommand(QStringLiteral("Runtime.evaluate"), {{QStringLiteral("expression"), probe}}, [this, self](const QJsonObject &reply) {
                if (reply.value(QStringLiteral("result")).toObject().value(QStringLiteral("value")).toBool()) {
                    m_expression = m_prepare;
                    evaluatePage();
                    return;
                }
                const int id = m_commandId;
                QTimer::singleShot(750, this, [this, id, self] {
                    if (m_done && id == m_commandId)
                        self(self);
                });
            }, true);
        };
        poll(poll);
    };
    if (m_browser.showOnCaptcha())
        sendCommand(QStringLiteral("Page.bringToFront"), {}, startPolling, true);
    else
        startPolling({});
}

void CdpBrowserTab::evaluateExpression()
{
    sendCommand(QStringLiteral("Runtime.evaluate"),
                {{QStringLiteral("expression"), m_expression},
                 {QStringLiteral("awaitPromise"), true},
                 {QStringLiteral("returnByValue"), true}}, [this](const QJsonObject &result) {
        const QJsonObject value = result.value(QStringLiteral("result")).toObject().value(QStringLiteral("value")).toObject();
        if (!m_readResult.isEmpty() && value.value(QStringLiteral("ready")).toBool()) {
            sendCommand(QStringLiteral("Input.insertText"), {{QStringLiteral("text"), m_input}}, [this](const QJsonObject &) {
                m_expression = m_readResult;
                evaluateExpression();
            }, true);
            return;
        }
        const QString error = value.value(QStringLiteral("error")).toString();
        if (error == QStringLiteral("verification") && !m_verifying && m_browser.canVerify()) {
            // Some challenges complete automatically during the initial page load
            const int id = m_commandId;
            QTimer::singleShot(2500, this, [this, id] {
                if (!m_done || id != m_commandId) return;
                const auto probe = QStringLiteral(R"JS(
                    location.pathname.startsWith('/showcaptcha') ||
                    !!document.querySelector('#challenge-widget, #challenge-running')?.getClientRects().length
                )JS");
                sendCommand(QStringLiteral("Runtime.evaluate"), {{QStringLiteral("expression"), probe}},
                            [this](const QJsonObject &reply) {
                    if (reply.value("result").toObject().value("value").toBool()) {
                        requestVerification();
                    } else {
                        m_expression = m_prepare;
                        evaluateExpression();
                    }
                }, true);
            });
            return;
        }
        const auto recovery = m_recovery ? m_recovery(value) : Recovery::None;
        if (recovery == Recovery::Invalidate || recovery == Recovery::Reload || error == "verification")
            m_loadedUrl = QUrl{};
        if (!m_inputRetried && (recovery == Recovery::Reload || recovery == Recovery::RetryInput)) {
            m_inputRetried = true;
            m_expression = m_prepare;
            if (recovery == Recovery::Reload)
                navigate();
            else
                evaluatePage();
            return;
        }
        const bool minimize = m_verifying && m_browser.endVerification() && error != "verification";
        m_verifying = false;
        const auto finish = [this, value] {
            m_deadline.stop();
            auto done = std::exchange(m_done, {});
            done(value, {});
        };
        if (minimize)
            setWindowState(QStringLiteral("minimized"), finish);
        else
            finish();
    }, true);
}

void CdpBrowserTab::fail(const QString &message)
{
    auto done = std::exchange(m_done, {});
    m_deadline.stop();
    m_command = {};
    m_commandId = 0;

    if (std::exchange(m_verifying, false)) m_browser.endVerification();

    m_loadedUrl = QUrl{};

    if (done)
        done({}, message);

}
