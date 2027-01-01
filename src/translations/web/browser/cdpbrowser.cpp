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

#include "cdpbrowser.h"
#include "browserdetector.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <utility>

#ifdef Q_OS_LINUX
#include <X11/Xlib.h>

static bool hasXWayland()
{
    if (qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") || qEnvironmentVariableIsEmpty("DISPLAY"))
        return false;

    Display *display = XOpenDisplay(nullptr);
    if (!display) return false;
    XCloseDisplay(display);
    return true;
}
#endif

CdpBrowser::CdpBrowser(QObject *parent)
    : QObject(parent)
    , m_profile(QDir::temp().filePath(QStringLiteral("at-browser-XXXXXX")))
{
    m_socket.setProxy(QNetworkProxy::NoProxy);
    m_process.setStandardOutputFile(QProcess::nullDevice());
    m_process.setStandardErrorFile(QProcess::nullDevice());
    m_startupPoll.setInterval(100);
    m_deadline.setSingleShot(true);
    connect(&m_startupPoll, &QTimer::timeout, this, &CdpBrowser::openSocket);
    connect(&m_deadline, &QTimer::timeout, this, [this] {
        stop(tr("Timed out while connecting to the browser"));
    });
    connect(&m_socket, &QWebSocket::connected, this, [this] {
        m_deadline.stop();
        emit connected();
    });
    connect(&m_socket, &QWebSocket::textMessageReceived, this, [this](const QString &message) {
        const auto reply = QJsonDocument::fromJson(message.toUtf8()).object();
        if (reply.contains("id") || reply.value("method") == "Target.detachedFromTarget")
            emit response(reply);
    });
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const auto socketError = &QWebSocket::errorOccurred;
#else
    const auto socketError = QOverload<QAbstractSocket::SocketError>::of(&QWebSocket::error);
#endif
    connect(&m_socket, socketError, this, [this] {
        if (m_browserStarted)
            stop(tr("Could not connect to the browser (%1)").arg(m_socket.errorString()));
    });
    connect(&m_socket, &QWebSocket::disconnected, this, [this] {
        if (m_browserStarted)
            stop(tr("Connection to the browser was lost"));
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && m_browserStarted)
            stop(tr("Could not start the configured browser"));
    });
    connect(&m_process, &QProcess::finished, this, [this] {
        if (m_browserStarted)
            stop(m_deadline.isActive() && !m_directory.isEmpty()
                     ? tr("The browser closed during startup. If another browser is using the profile at %1, close it and retry.").arg(QDir::toNativeSeparators(profilePath()))
                     : tr("The browser exited during translation"));
    });
}

CdpBrowser::~CdpBrowser()
{
    blockSignals(true);
    // Let Chromium flush profile data before QTemporaryDir removes the directory
    if (isConnected()) {
        send({{"method", "Browser.close"}});
        m_socket.flush();
        m_process.waitForFinished(1500);
    }
    stop({});
    if (m_process.state() != QProcess::NotRunning && !m_process.waitForFinished(1500)) {
        m_process.kill();
        m_process.waitForFinished(1000);
    }
}

int CdpBrowser::send(QJsonObject message)
{
    message.insert("id", ++m_nextId);
    m_socket.sendTextMessage(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact)));
    return m_nextId;
}

void CdpBrowser::ensureStarted()
{
    if (isConnected() || m_deadline.isActive()) return;
    m_deadline.start(15000);
    m_executable = m_browser.isEmpty() ? BrowserDetector::availableBrowsers().value(0) : m_browser;
    if (m_executable.isEmpty() || (m_directory.isEmpty() ? !m_profile.isValid() : !QDir().mkpath(m_directory))) {
        stop(m_executable.isEmpty() ? tr("Select an installed Chromium-based browser")
                                    : tr("Could not create the browser profile folder in %1").arg(QDir::toNativeSeparators(m_directory.isEmpty() ? QDir::tempPath() : m_directory)));
        return;
    }

    m_startupPoll.start();
    openSocket();
}

void CdpBrowser::openSocket()
{
    if (!m_browserStarted) {
        if (m_process.state() != QProcess::NotRunning)
            return;
        QFile activePort(QDir(profilePath()).filePath(QStringLiteral("DevToolsActivePort")));
        m_previousEndpoint = activePort.open(QIODevice::ReadOnly) ? activePort.readAll() : QByteArray{};
        m_browserStarted = true;
        QStringList arguments{QStringLiteral("--remote-debugging-address=127.0.0.1"),
                              QStringLiteral("--remote-debugging-port=0"),
                              QStringLiteral("--no-first-run"),
                              QStringLiteral("--window-size=1280,900"),
                              QStringLiteral("--user-data-dir=") + profilePath(),
                              QStringLiteral("about:blank")};
        m_minimizeOnStart = m_mode == BrowserMode::Minimized;
        if (m_minimizeOnStart) {
            arguments.prepend(QStringLiteral("--start-minimized"));
#ifdef Q_OS_LINUX
            // Native Wayland can leave the window minimized when CDP restores it for a CAPTCHA
            if (hasXWayland())
                arguments.prepend(QStringLiteral("--ozone-platform=x11"));
#endif
        }
        if (headless())
            arguments.prepend(QStringLiteral("--headless"));

        m_process.start(m_executable, arguments);
        return;
    }

    QFile file(QDir(profilePath()).filePath(QStringLiteral("DevToolsActivePort")));
    if (!file.open(QIODevice::ReadOnly))
        return;

    if (file.peek(4096) == m_previousEndpoint)
        return;

    const int port = file.readLine().trimmed().toInt();
    const QString path = QString::fromLatin1(file.readLine().trimmed());
    if (port <= 0 || port > 65535 || !path.startsWith(QStringLiteral("/devtools/browser/")))
        return;

    m_startupPoll.stop();
    QUrl url;
    url.setScheme(QStringLiteral("ws"));
    url.setHost(QStringLiteral("127.0.0.1"));
    url.setPort(port);
    url.setPath(path);
    m_socket.open(url);
}

bool CdpBrowser::takeStartupMinimize()
{
    return std::exchange(m_minimizeOnStart, false);
}

bool CdpBrowser::endVerification()
{
    return --m_verifications == 0 && std::exchange(m_minimizeAfterCheck, false);
}

void CdpBrowser::showForVerification()
{
    stop({});
    m_visibleForCheck = true;
    m_minimizeAfterCheck = true;
    ensureStarted();
}

void CdpBrowser::stop(const QString &error)
{
    m_visibleForCheck = false;
    m_minimizeAfterCheck = false;
    m_startupPoll.stop();
    m_deadline.stop();
    m_browserStarted = false;
    m_socket.abort();
    if (m_process.state() != QProcess::NotRunning)
        m_process.terminate();

    emit reset(error);
}

bool CdpBrowser::configure(const QString &browser, BrowserMode mode, const QString &directory, bool showOnCaptcha)
{
    if (m_browser == browser && m_mode == mode && m_directory == directory && m_showOnCaptcha == showOnCaptcha)
        return false;

    stop(tr("Browser translation settings changed"));
    m_browser = browser;
    m_mode = mode;
    m_showOnCaptcha = showOnCaptcha;
    m_directory = directory;
    return true;
}

QString CdpBrowser::profilePath() const
{
    return m_directory.isEmpty() ? m_profile.path() : m_directory;
}
