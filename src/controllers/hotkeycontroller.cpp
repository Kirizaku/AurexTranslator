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

#include "hotkeycontroller.h"

#include "src/utils/hotkeys.h"
#ifdef Q_OS_LINUX
#include "src/utils/portal_hotkeys.h"
#endif

HotkeyController::HotkeyController(QObject *parent)
    : QObject(parent) {}

void HotkeyController::initialize(Mode mode)
{
    if (m_initialized) return;

    m_initialized = true;
    m_mode = mode;

    if (m_mode == X11) {
        m_captureRegionHotKey = new HotKeys(this);
        connect(m_captureRegionHotKey, &HotKeys::activated,
                this, &HotkeyController::captureRegionTriggered);

        m_captureInnerRegionHotKey = new HotKeys(this);
        connect(m_captureInnerRegionHotKey, &HotKeys::activated,
                this, &HotkeyController::captureInnerRegionTriggered);

        m_showHistoryHotKey = new HotKeys(this);
        connect(m_showHistoryHotKey, &HotKeys::activated,
                this, &HotkeyController::showHistoryTriggered);

        m_retranslateHotKey = new HotKeys(this);
        connect(m_retranslateHotKey, &HotKeys::activated,
                this, &HotkeyController::retranslateTriggered);

        m_toggleSpeechHotKey = new HotKeys(this);
        connect(m_toggleSpeechHotKey, &HotKeys::activated,
                this, &HotkeyController::toggleSpeechTriggered);

        m_speakTextHotKey = new HotKeys(this);
        connect(m_speakTextHotKey, &HotKeys::activated,
                this, &HotkeyController::speakTextTriggered);

        m_stopSpeechHotKey = new HotKeys(this);
        connect(m_stopSpeechHotKey, &HotKeys::activated,
                this, &HotkeyController::stopSpeechTriggered);

        m_toggleOutputWindowHotKey = new HotKeys(this);
        connect(m_toggleOutputWindowHotKey, &HotKeys::activated,
                this, &HotkeyController::toggleOutputWindowTriggered);

        m_toggleOverlayHotKey = new HotKeys(this);
        connect(m_toggleOverlayHotKey, &HotKeys::activated,
                this, &HotkeyController::toggleOverlayTriggered);

        m_editOverlayHotKey = new HotKeys(this);
        connect(m_editOverlayHotKey, &HotKeys::activated,
                this, &HotkeyController::editOverlayTriggered);
    }
#ifdef Q_OS_LINUX
    else {
        m_portalHotKeys = new PortalHotkeys(this);
        m_portalHotKeys->init();
        connect(m_portalHotKeys, &PortalHotkeys::activated,
                this, &HotkeyController::onPortalActivated);
    }
#endif
}

void HotkeyController::setCaptureRegionShortcut(const QKeySequence &seq)
{
    if (m_captureRegionHotKey) m_captureRegionHotKey->setShortcut(seq);
}

void HotkeyController::setCaptureInnerRegionShortcut(const QKeySequence &seq)
{
    if (m_captureInnerRegionHotKey) m_captureInnerRegionHotKey->setShortcut(seq);
}

void HotkeyController::setShowHistoryShortcut(const QKeySequence &seq)
{
    if (m_showHistoryHotKey) m_showHistoryHotKey->setShortcut(seq);
}

void HotkeyController::setRetranslateShortcut(const QKeySequence &seq)
{
    if (m_retranslateHotKey) m_retranslateHotKey->setShortcut(seq);
}

void HotkeyController::setToggleSpeechShortcut(const QKeySequence &seq)
{
    if (m_toggleSpeechHotKey) m_toggleSpeechHotKey->setShortcut(seq);
}

void HotkeyController::setSpeakTextShortcut(const QKeySequence &seq)
{
    if (m_speakTextHotKey) m_speakTextHotKey->setShortcut(seq);
}

void HotkeyController::setStopSpeechShortcut(const QKeySequence &seq)
{
    if (m_stopSpeechHotKey) m_stopSpeechHotKey->setShortcut(seq);
}

void HotkeyController::setToggleOutputWindowShortcut(const QKeySequence &seq)
{
    if (m_toggleOutputWindowHotKey) m_toggleOutputWindowHotKey->setShortcut(seq);
}

void HotkeyController::setToggleOverlayShortcut(const QKeySequence &seq)
{
    if (m_toggleOverlayHotKey) m_toggleOverlayHotKey->setShortcut(seq);
}

void HotkeyController::setEditOverlayShortcut(const QKeySequence &seq)
{
    if (m_editOverlayHotKey) m_editOverlayHotKey->setShortcut(seq);
}

QPair<quint32, quint32> HotkeyController::editOverlayNativeShortcut() const
{
    if (!m_editOverlayHotKey || m_mode != X11) return {};
    const auto shortcut = m_editOverlayHotKey->nativeShortcut();
    return shortcut.isValid() ? qMakePair(shortcut.key, shortcut.modifier) : QPair<quint32, quint32>{};
}

void HotkeyController::onPortalActivated(const QString &shortcutId)
{
    if (shortcutId == QStringLiteral("CaptureRegion")) {
        emit captureRegionTriggered();
    } else if (shortcutId == QStringLiteral("CaptureInnerRegion")) {
        emit captureInnerRegionTriggered();
    } else if (shortcutId == QStringLiteral("HistoryTranslation")) {
        emit showHistoryTriggered();
    } else if (shortcutId == QStringLiteral("ManualTranslate")) {
        emit retranslateTriggered();
    } else if (shortcutId == QStringLiteral("ToggleSpeech")) {
        emit toggleSpeechTriggered();
    } else if (shortcutId == QStringLiteral("SpeakText")) {
        emit speakTextTriggered();
    } else if (shortcutId == QStringLiteral("StopSpeech")) {
        emit stopSpeechTriggered();
    } else if (shortcutId == QStringLiteral("ToggleOutputWindow")) {
        emit toggleOutputWindowTriggered();
    } else if (shortcutId == QStringLiteral("ToggleOverlay")) {
        emit toggleOverlayTriggered();
    } else if (shortcutId == QStringLiteral("EditOverlay")) {
        emit editOverlayTriggered();
    }
}
