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

#pragma once

#include "src/translations/web/browser/browsermode.h"
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <QWebSocket>

class CdpBrowser : public QObject
{
    Q_OBJECT
public:
    explicit CdpBrowser(QObject *parent = nullptr);
    ~CdpBrowser() override;
    bool configure(const QString &browser, BrowserMode mode, const QString &directory, bool showOnCaptcha);
    bool isConnected() const { return m_socket.state() == QAbstractSocket::ConnectedState; }
    void ensureStarted();
    void showForVerification();
    bool headless() const { return m_mode == BrowserMode::Headless && !m_visibleForCheck; }
    bool canVerify() const { return !headless() || m_showOnCaptcha; }
    bool showOnCaptcha() const { return m_showOnCaptcha; }
    bool backgroundTabs() const { return m_mode != BrowserMode::Visible || m_verifications > 0; }
    bool takeStartupMinimize();
    void windowRestored() { m_minimizeAfterCheck = true; }
    void beginVerification() { ++m_verifications; }
    bool endVerification();
    int send(QJsonObject message);

signals:
    void connected();
    void response(const QJsonObject &message);
    void reset(const QString &error);

private:
    void openSocket();
    void stop(const QString &error);
    QString profilePath() const;

    QString m_browser;
    QString m_executable;
    QString m_directory;
    QByteArray m_previousEndpoint;
    BrowserMode m_mode = BrowserMode::Minimized;
    bool m_minimizeOnStart = false;
    bool m_minimizeAfterCheck = false;
    bool m_showOnCaptcha = true;
    bool m_visibleForCheck = false;
    bool m_browserStarted = false;
    int m_verifications = 0;
    int m_nextId = 0;
    QTemporaryDir m_profile;
    QProcess m_process;
    QWebSocket m_socket;
    QTimer m_startupPoll;
    QTimer m_deadline;
};
