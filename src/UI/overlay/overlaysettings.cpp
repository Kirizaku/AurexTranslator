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

#include "src/UI/mainwindow.h"
#include "ui_mainwindow.h"
#include "ui_overlaysettingsdialog.h"

#include "src/controllers/hotkeycontroller.h"
#include "src/controllers/overlaycontroller.h"
#include "src/controllers/overlayhookbridge.h"
#include "src/utils/config.h"
#include "src/utils/fontcatalog.h"
#include "src/utils/logger.h"
#include "src/utils/overlay_protocol.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QScopedValueRollback>

#ifdef Q_OS_WIN
#include <Windows.h>
#endif

void MainWindow::setupOverlaySettingsConnections()
{
    connect(m_overlaySettingsDialog, &OverlaySettingsDialog::previewRequested, this, [this] {
        m_overlayController->setPreviewActive(true);
    });
    connect(m_overlaySettingsDialog, &OverlaySettingsDialog::previewFinished, this, [this] {
        m_overlayController->setPreviewActive(false);
    });
    connect(m_overlaySettingsDialog, &OverlaySettingsDialog::styleChanged,
            this, &MainWindow::pushOverlayStyleToController);
    connect(m_overlaySettingsDialog, &OverlaySettingsDialog::appearanceEditFinished, this, [this](int command) {
        if (!m_applyingOverlaySettings)
            saveOverlayAppearance(command);
    });
    connect(m_overlaySettingsDialog, &OverlaySettingsDialog::positionEditFinished,
            this, &MainWindow::saveOverlayPosition);
    connect(m_overlaySettingsDialog, &OverlaySettingsDialog::showOptionsChanged, this, [this] {
        pushOverlayStyleToController();
        pushOverlayUiState();
    });
}

void MainWindow::pushOverlayStyleToController()
{
    if (m_applyingOverlaySettings)
        return;

    QRectF zone = m_overlaySettingsDialog->position();
    if (m_overlaySettingsDialog->positionMode() == 0) {
        const QRectF roi = m_opencv->normalizedRoi(m_lastFrame.width(), m_lastFrame.height());
        if (!roi.isEmpty())
            zone = QRectF(roi.center().x(), roi.bottom(), roi.width(), roi.height());
    }

    m_overlayController->setAppearance(m_overlaySettingsDialog->appearance(), zone);
}

// ===============================================================
//              Editing the panel in the game
// ===============================================================

void MainWindow::toggleOverlayEdit()
{
#ifdef Q_OS_WIN
    static QElapsedTimer lastPress;
    if (lastPress.isValid() && lastPress.elapsed() < 250) return;
    if (lastPress.isValid()) lastPress.restart(); else lastPress.start();
#endif
    if (!ui->outputTextInGameOverlay->isChecked() || !ui->overlayMouseControlCheck->isChecked()) {
        Log(Logger::Level::Info, tr("[Overlay] Enable the in-game text overlay and mouse control in Output settings."));
        return;
    }
    if (!m_overlayEditing && !m_overlayController->interactSupported())
        return;

    m_overlayEditing = !m_overlayEditing;
    m_overlayController->setInteractive(m_overlayEditing);
}

void MainWindow::updateOverlayEditUi(bool interacting, int reason)
{
    if (!interacting && m_overlayEditing &&
        (reason == AT_OVERLAY_INTERACT_CLOSED || reason == AT_OVERLAY_INTERACT_NO_WINDOW)) {
        m_overlayEditing = false;
        if (reason == AT_OVERLAY_INTERACT_NO_WINDOW) {
            Log(Logger::Level::Info, tr("[Overlay] Cannot take the mouse in this game (its window is not known to the overlay)."));
        }
    } else if (!interacting && m_overlayEditing && reason == AT_OVERLAY_INTERACT_REFUSED) {
        Log(Logger::Level::Info, tr("[Overlay] The game does not let go of the mouse right now; the panel cannot be moved until it does."));
    }
}

void MainWindow::onOverlayZoneEdited(float zoneX, float zoneY, float zoneW, float zoneH)
{
    const QRectF zone(zoneX, zoneY, zoneW, zoneH);
    m_overlaySettingsDialog->setCustomPosition(zone);
    m_overlayController->setAppearance(m_overlayController->appearance(), zone);
    m_overlayController->saveOverlaySettings({
        {"position_mode", 1},
        {"zone_x", zoneX},
        {"zone_y", zoneY},
        {"zone_w", zoneW},
        {"zone_h", zoneH},
    });
}

// A button of the controls in the game was pressed
void MainWindow::onOverlayCommand(int command, float arg0, float arg1, float arg2, float arg3, quint32 pid, quint32 requestId, bool persistSettings)
{
    QString fontPath;
    if (command == AT_OVERLAY_CMD_SET_FONT) {
        const int index = qRound(arg0);
        if (m_fontCatalog && index >= 0 && index < m_fontCatalog->names().size()) {
            fontPath = index == 0 ? QStringLiteral("") : m_fontCatalog->pathAt(index);
        }
    }
    if (m_overlayController->applyAppearanceCommand(command, arg0, arg1, arg2, arg3, fontPath)) {
        {
            const QScopedValueRollback applying(m_applyingOverlaySettings, true);
            m_overlaySettingsDialog->setAppearance(m_overlayController->appearance());
        }
        if (command == AT_OVERLAY_CMD_SET_FONT || command == AT_OVERLAY_CMD_SET_SHOW)
            pushOverlayUiState();

        if (requestId)
            m_overlayController->acknowledgeSettings(pid, requestId);

        if (requestId && persistSettings)
            m_overlayController->saveAppearance(command);

        return;
    }
    if (command == AT_OVERLAY_CMD_SET_FONT) {
        if (requestId)
            m_overlayController->acknowledgeSettings(pid, requestId);
        return;
    }

    switch (command) {
    case AT_OVERLAY_CMD_EDIT_SHORTCUT:
        toggleOverlayEdit();
        break;
    case AT_OVERLAY_CMD_SET_TRANSLATION_HIDDEN:
        m_overlayController->setHiddenByHotkey(arg0 != 0.0f);
        if (requestId)
            m_overlayController->acknowledgeSettings(pid, requestId);
        break;
    case AT_OVERLAY_CMD_COPY:
        m_outputWindow->copyText();
        break;
    case AT_OVERLAY_CMD_CLEAR:
        m_outputWindow->clearTranslations();
        break;
    case AT_OVERLAY_CMD_RETRANSLATE:
        m_outputWindow->retranslate();
        break;
    case AT_OVERLAY_CMD_SPEECH_TOGGLE:
        toggleSpeech(false);
        break;
    case AT_OVERLAY_CMD_SPEAK_LAST:
        speakLastText();
        break;
    case AT_OVERLAY_CMD_SPEECH_STOP:
        on_speechStopButton_clicked();
        break;

    case AT_OVERLAY_CMD_OCR_SET_ZONE:
    case AT_OVERLAY_CMD_OCR_SET_IGNORE: {
        if (!ocrChoosableInGame())
            break;
        const QRectF fractions = QRectF(arg0, arg1, arg2, arg3).intersected(QRectF(0, 0, 1, 1));
        const QRect rect = m_opencv->roiFromNormalized(fractions, m_lastFrame.width(), m_lastFrame.height());
        if (rect.width() < 2 || rect.height() < 2)
            break;
        if (command == AT_OVERLAY_CMD_OCR_SET_ZONE)
            m_regionSelector->applyRoi(rect);
        else
            m_regionSelector->applyInnerRoi(rect);
        break;
    }
    case AT_OVERLAY_CMD_OCR_BEGIN:
        if (!ocrChoosableInGame())
            break;
        if (arg0 > 0.5f && m_regionSelector->getIsRectBrushEmpty()) {
            Log(Logger::Level::Info, tr("[Overlay] Select an OCR region first"));
            break;
        }
        m_regionSelector->setInnerBrushActive(arg0 > 0.5f);
        break;
    case AT_OVERLAY_CMD_INJECT_HOOK:
        manualInjectHook();
        break;
    case AT_OVERLAY_CMD_PLUGIN_OPEN:
        openOverlayPluginSettings();
        break;
    case AT_OVERLAY_CMD_SET_HISTORY_LIMIT:
        m_outputWindow->setHistoryLimit(qBound(1, qRound(arg0), 100));
        break;
    case AT_OVERLAY_CMD_SET_MENU_SCALE:
        if (persistSettings) {
            m_overlayController->saveOverlaySettings({
                {"menu_scale_auto", arg0 > 0.5f},
                {"menu_scale_percent", qBound(60, qRound(arg1), 150)},
            });
            pushOverlayUiState();
        }
        break;
    case AT_OVERLAY_CMD_SET_SPEED:
        applyFlushMs(qBound(50, qRound(arg0), 2000));
        break;
    default:
        if (m_overlayHookBridge)
            m_overlayHookBridge->handleCommand(command, arg0, arg1, arg2);
        break;
    }
}

void MainWindow::saveOverlayAppearance(int command)
{
    if (!m_loadingOutputSettings)
        m_overlayController->saveAppearance(command);
}

void MainWindow::saveOverlayPosition()
{
    if (m_loadingOutputSettings || m_applyingOverlaySettings)
        return;

    const QRectF zone = m_overlaySettingsDialog->position();
    m_overlayController->saveOverlaySettings({
        {"position_mode", m_overlaySettingsDialog->positionMode()},
        {"zone_x", zone.x()},
        {"zone_y", zone.y()},
        {"zone_w", zone.width()},
        {"zone_h", zone.height()},
    });
}

bool MainWindow::ocrChoosableInGame() const
{
    return ui->outputModeOverlayRadio->isChecked() && m_overlayHasActiveGame && !m_lastFrame.isNull();
}

void MainWindow::pushOverlayOcrZones()
{
    if (!ocrChoosableInGame()) {
        m_overlayController->setOcrZones(QRectF(), QRectF());
        return;
    }
    const int width = m_lastFrame.width(), height = m_lastFrame.height();
    m_overlayController->setOcrZones(m_opencv->normalizedRoi(width, height),
                                     m_opencv->normalizedIgnoreRoi(width, height));
}

// What the controls in the game show of the state of the app
void MainWindow::pushOverlayUiState()
{
    if (m_applyingOverlaySettings)
        return;

    auto *dialog = m_overlaySettingsDialog->ui;
    quint8 show = 0;
    if (dialog->overlayShowSourceCheck->isChecked()) show |= AT_OVERLAY_SHOW_SOURCE;
    if (dialog->overlayShowOriginalCheck->isChecked()) show |= AT_OVERLAY_SHOW_ORIGINAL;
    if (dialog->overlayShowTranslatorNameCheck->isChecked()) show |= AT_OVERLAY_SHOW_TRANSLATOR_NAME;

    // the font in use as the index of the list the game was sent
    const int fontIndex = m_fontCatalog ? m_fontCatalog->indexOfPath(m_overlaySettingsDialog->appearance().fontPath) : -1;

    const QString locale = Config::getValue("general").toJsonObject().value("language").toString();
    const quint8 uiFlags = m_outputWindow->uiFlags()
                           | (ocrChoosableInGame() ? AT_OVERLAY_UI_OCR_AVAILABLE : 0)
                           | (m_overlayController->isHiddenByHotkey() ? AT_OVERLAY_UI_TRANSLATION_HIDDEN : 0);
    const int speedMs = (uiFlags & AT_OVERLAY_UI_SPEED_AVAILABLE) ? storedFlushMs(currentHookTargetKey()) : 0;
    const QJsonObject overlayConfig = Config::getValue("output").toJsonObject().value("overlay").toObject();
    const quint8 menuScaleAuto = overlayConfig.value("menu_scale_auto").toBool(true) ? 1 : 0;
    const quint8 menuScalePercent = quint8(qBound(60, overlayConfig.value("menu_scale_percent").toInt(100), 150));

    quint8 editKeycode = 0, editModifiers = 0;
#ifdef Q_OS_LINUX
    const auto shortcut = m_hotkeyController->editOverlayNativeShortcut();
    if (shortcut.first <= 255 && shortcut.second <= 255) {
        editKeycode = quint8(shortcut.first);
        editModifiers = quint8(shortcut.second);
    }
#elif defined(Q_OS_WIN)
    const QKeySequence shortcut = ui->generalHotkeyEditOverlayEdit->keySequence();
    if (shortcut.count() == 1) {
        const QKeyCombination combination = shortcut[0];
        const int key = int(combination.key());
        if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9))
            editKeycode = quint8(key);
        else if (key >= Qt::Key_F1 && key <= Qt::Key_F24)
            editKeycode = quint8(VK_F1 + key - Qt::Key_F1);
        else if (key == Qt::Key_Space) editKeycode = VK_SPACE;
        else if (key == Qt::Key_Tab) editKeycode = VK_TAB;
        else if (key == Qt::Key_Escape) editKeycode = VK_ESCAPE;
        const auto mods = combination.keyboardModifiers();
        if (mods & Qt::ControlModifier) editModifiers |= 1;
        if (mods & Qt::AltModifier) editModifiers |= 2;
        if (mods & Qt::ShiftModifier) editModifiers |= 4;
        if (mods & Qt::MetaModifier) editModifiers |= 8;
    }
#endif
    m_overlayController->setUiState(uiFlags, quint16(speedMs), show,
                                   fontIndex >= 0 ? quint16(fontIndex) : quint16(AT_OVERLAY_FONT_NONE),
                                   quint8(m_outputWindow->historyLimit()), editKeycode, editModifiers,
                                   menuScaleAuto, menuScalePercent, locale);
}
