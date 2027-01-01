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

#ifndef CDPBROWSERTAB_H
#define CDPBROWSERTAB_H

#include <QJsonObject>
#include <QTimer>

#include <functional>

#include <QUrl>

class CdpBrowser;

class CdpBrowserTab : public QObject
{
    Q_OBJECT

public:
    explicit CdpBrowserTab(CdpBrowser &browser);
    enum class Recovery { None, RetryInput, Reload, Invalidate };
    using RecoveryPolicy = std::function<Recovery(const QJsonObject &)>;
    using Evaluation = std::function<void(const QJsonObject &, const QString &)>;
    void evaluate(const QUrl &url, const QString &expression, Evaluation callback);
    void evaluateWithInput(const QUrl &url, const QString &prepare, const QString &text,
                           const QString &readResult, Evaluation callback,
                           const QString &navigationProbe = {}, RecoveryPolicy recovery = {});

signals:
    void verificationRequired();

private:
    using CommandCallback = std::function<void(const QJsonObject &)>;

    void navigate();
    void openPage();
    void recoverTab();
    void waitForPage();
    void evaluatePage();
    void evaluateExpression();
    void setWindowState(const QString &state, std::function<void()> next);
    void requestVerification();
    void waitForVerification();
    void sendCommand(const QString &method, const QJsonObject &params,
                     CommandCallback callback, bool pageCommand = false);
    void receiveMessage(const QJsonObject &response);
    void fail(const QString &message);

    CdpBrowser &m_browser;
    RecoveryPolicy m_recovery;
    QString m_target;
    QUrl m_loadedUrl;
    QUrl m_url;
    bool m_waiting = false;
    QString m_expression;
    QString m_input;
    QString m_prepare;
    bool m_tabRetried = false;
    bool m_inputRetried = false;
    QString m_readResult;
    QString m_navigationProbe;
    QString m_timeoutMessage;
    bool m_verifying = false;
    QTimer m_deadline;
    QString m_session;
    int m_commandId = 0;
    bool m_windowCommand = false;
    CommandCallback m_command;
    Evaluation m_done;
};

#endif
