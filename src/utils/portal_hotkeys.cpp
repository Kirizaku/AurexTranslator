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

#include "portal_hotkeys.h"
#include "src/utils/logger.h"

using Shortcuts = QList<QPair<QString, QVariantMap>>;

PortalHotkeys::PortalHotkeys(QObject *parent)
    : QObject(parent)
{}

PortalHotkeys::~PortalHotkeys()
{
    delete m_portalShortcuts;
}

bool PortalHotkeys::init()
{
    qDBusRegisterMetaType<Shortcuts>();
    qDBusRegisterMetaType<QPair<QString,QVariantMap>>();

    {
        QDBusInterface registry(QLatin1String("org.freedesktop.portal.Desktop"),
                                QLatin1String("/org/freedesktop/portal/desktop"),
                                QLatin1String("org.freedesktop.host.portal.Registry"),
                                QDBusConnection::sessionBus());
        if (registry.isValid()) {
            QDBusReply<void> reply = registry.call(QLatin1String("Register"),
                                                   QStringLiteral("aurextranslator"),
                                                   QVariantMap());
            if (!reply.isValid()) {
                Log(Logger::Level::Warning,
                    QString("[shortcuts] Register failed: %1").arg(reply.error().message()));
            }
        }
    }

    m_portalShortcuts = new OrgFreedesktopPortalGlobalShortcutsInterface(QLatin1String("org.freedesktop.portal.Desktop"),
                                                                         QLatin1String("/org/freedesktop/portal/desktop"),
                                                                         QDBusConnection::sessionBus(), this);

    auto reply = m_portalShortcuts->CreateSession({
                                                   { QLatin1String("session_handle_token"), QString("hk%1").arg(m_sessionTokenCounter += 1) },
                                                   { QLatin1String("handle_token"), QString("hk%1").arg(m_requestTokenCounter += 1) },
                                                   });

    reply.waitForFinished();
    if (reply.isError()) {
        Log(Logger::Level::Warning, QString("[shortcuts] Couldn't get reply: %1").arg(reply.error().message()));
    } else {
        QDBusConnection::sessionBus().connect(QString(),
                                              reply.value().path(),
                                              QLatin1String("org.freedesktop.portal.Request"),
                                              QLatin1String("Response"),
                                              this,
                                              SLOT(gotGlobalShortcutsCreateSessionResponse(uint,QVariantMap)));
    }

    connect(m_portalShortcuts, &OrgFreedesktopPortalGlobalShortcutsInterface::Activated,
            this, &PortalHotkeys::handleActivated);

    return true;
}

void PortalHotkeys::gotGlobalShortcutsCreateSessionResponse(uint response, const QVariantMap& results)
{
    if (response != 0) {
        Log(Logger::Level::Warning, QString("[shortcuts] Failed to create a global shortcuts session: %1").arg(response));
        return;
    }

    m_globalShortcutsSession = QDBusObjectPath(results["session_handle"].toString());

    bindShortcuts();
}

void PortalHotkeys::bindShortcuts()
{
    Shortcuts shortcuts = {
        { QStringLiteral("CaptureRegion"), { { QStringLiteral("description"), QStringLiteral("Capture OCR Region") } } },
        { QStringLiteral("CaptureInnerRegion"), { { QStringLiteral("description"), QStringLiteral("Select Ignore Region") } } },
        { QStringLiteral("HistoryTranslation"), { { QStringLiteral("description"), QStringLiteral("Show/Hide History Translation") } } },
        { QStringLiteral("ManualTranslate"), { { QStringLiteral("description"), QStringLiteral("Manual Translate") } } },
        { QStringLiteral("ToggleSpeech"), { { QStringLiteral("description"), QStringLiteral("Toggle Speech") } } },
        { QStringLiteral("SpeakText"), { { QStringLiteral("description"), QStringLiteral("Speak the Last Text") } } },
        { QStringLiteral("StopSpeech"), { { QStringLiteral("description"), QStringLiteral("Stop Speaking") } } },
        { QStringLiteral("ToggleOutputWindow"), { { QStringLiteral("description"), QStringLiteral("Show/Hide Translation Window") } } },
        { QStringLiteral("ToggleOverlay"), { { QStringLiteral("description"), QCoreApplication::translate("MainWindow", "Show/Hide translation window in game") } } },
        { QStringLiteral("EditOverlay"), { { QStringLiteral("description"), QCoreApplication::translate("MainWindow", "Open/Close overlay menu") } } }
    };

    auto reply = m_portalShortcuts->BindShortcuts(m_globalShortcutsSession, shortcuts, 0, {{ "handle_token", QString("hk%1").arg(m_requestTokenCounter += 1) }} );
    reply.waitForFinished();
    if (reply.isError()) {
        Log(Logger::Level::Warning, QString("[shortcuts] Failed to call BindShortcuts: %1").arg(reply.error().message()));
        return;
    }
}

void PortalHotkeys::handleActivated(const QDBusObjectPath &session_handle, const QString &shortcut_id, qulonglong timestamp, const QVariantMap &options)
{
    emit activated(shortcut_id);
}
