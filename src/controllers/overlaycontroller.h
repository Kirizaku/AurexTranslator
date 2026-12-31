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

#ifndef OVERLAYCONTROLLER_H
#define OVERLAYCONTROLLER_H

#include <QObject>
#include <QPointer>
#include <QRectF>
#include <QThread>

#include "src/utils/pluginloader.h"
#include "overlayappearance.h"

class HookTextModel;
class PluginInterface;
class OverlayCaptureServer;

class OverlayController : public QObject
{
    Q_OBJECT

public:
    explicit OverlayController(QObject *parent = nullptr);
    ~OverlayController() override;

    void setPlugin(PluginInterface *plugin);
    bool isPluginLoaded() const { return m_injectorPlugin != nullptr; }
    void setRegistry(const QList<PluginManager::PluginInfo> &registry);
    bool isRunning() const { return m_running; }
    void replayGameState();

    QString installVulkanSupport(bool *ok = nullptr);
    QString uninstallVulkanSupport();
    bool isVulkanLayerRegistered() const;
    QString launcherPath() const;

    void setFrameCaptureAllowed(bool allowed);
    const OverlayAppearance &appearance() const { return m_appearance; }
    void setAppearance(const OverlayAppearance &appearance, const QRectF &zone);
    bool applyAppearanceCommand(int command, float arg0, float arg1, float arg2, float arg3,
                                const QString &fontPath);
    void saveAppearance(int command);
    void saveOverlaySettings(const QJsonObject &values);

    // Edit the panel in the game with the mouse. Asks the active game's hook for the mouse;
    // interactChanged() tells what came of it
    void setInteractive(bool on);
    void acknowledgeSettings(quint32 pid, quint32 requestId);
    bool isInteractive() const { return m_interactive; }
    bool interactSupported() const { return m_interactSupported; }

    // What the controls in the game show (AT_OVERLAY_UI_* flags, text output speed, history)
    void setUiState(quint8 flags, quint16 speedMs, quint8 showFlags, quint16 fontIndex, quint8 historyLimit,
                    quint8 editKeycode, quint8 editModifiers, quint8 menuScaleAuto,
                    quint8 menuScalePercent, const QString &locale);
    void setHistory(const QStringList &entries);
    void setFonts(const QStringList &names);
    void setHookModel(HookTextModel *model);
    void setHooks(int mode, int burstMs, quint32 orderVersion, const QByteArray &records);
    void setOcrZones(const QRectF &zone, const QRectF &ignore);
    void setIcons(const QByteArray &masks, int size);
    void showPluginSettings(int kind, const QByteArray &records);

    void restorePersistedGames();
    void ensureKnownGamesLoaded();

public slots:
    void addGame(const QString &exe);
    void removeGame(const QString &exe);
    void switchToGame(const QString &exe);
    void unloadAllGames();

    void start();
    void stop();

    void setPreviewActive(bool active);
    void setActiveGame(const QString &exe, quint32 pid = 0);
    void setTextDisplayEnabled(bool enabled);
    void setHiddenByHotkey(bool hidden);
    bool isHiddenByHotkey() const { return m_hiddenByHotkey; }
    void setTranslationResult(const QString &source, const QString &translatorName, const QString &original, const QString &result);
    void setOriginalText(const QString &source, const QString &original, bool translationPending);
    void clearTranslations();
    void clearResultsBySource(const QString &source);
    void clearResultsByTranslator(const QString &translatorName);

signals:
    void selectedGameChanged(const QString &exe);
    void interactiveChanged(bool interacting, int reason);
    void interactSupportedChanged(bool supported);
    void zoneEdited(float zoneX, float zoneY, float zoneW, float zoneH);
    // A button of the controls in the game was pressed (AT_OVERLAY_CMD_*)
    void commandReceived(int command, float arg0, float arg1, float arg2, float arg3, quint32 pid, quint32 requestId, bool persistSettings);
    void textEventReceived(int kind, const QByteArray &text);

    void infoMessage(const QString &message);
    void hiddenChanged(bool hidden);
    void sourceDisconnected();
    void gameListChanged(const QStringList &exeNames, const QList<quint32> &pids);
    void activeGameChanged(const QString &exe, quint32 pid);
    void managedGamesChanged(const QStringList &searchingGames,
                             const QStringList &injectingGames);
    void knownGamesChanged(const QStringList &otherGames);

private:
    QString selectedGame() const;
    void saveSelectedGame(const QString &exe);
    struct ManagedGame {
        bool processFound = false;
    };

    static const QString kPluginName;

    void announceActiveGame(const QString &exe, quint32 pid);

    void pushText(const QString &text);
    void recomposeAndPush();
    QString composeText() const;
    void emitManagedGamesChanged();
    void emitKnownGamesChanged();
    void onGameProcessFound(const QString &processName);
    void onGameProcessLost(const QString &processName);
    void stopGameSession(const QString &exe);
    bool startManaging(const QString &exe);
    void saveKnownGames() const;
    void loadKnownGames();

    PluginInterface *m_injectorPlugin = nullptr;
    QList<PluginManager::PluginInfo> m_registry;
    QMap<QString, ManagedGame> m_managedGames;
    QSet<QString> m_knownGames;
    QString m_currentGame;
    bool m_knownGamesLoaded = false;
    bool m_running = false;

    QStringList m_gameNames;
    QList<quint32> m_gamePids;
    QString m_activeGameExe;
    quint32 m_activeGamePid = 0;

    QThread m_captureThread;
    OverlayCaptureServer *m_captureServer = nullptr;

    struct TranslationEntry {
        QString source;
        QString translatorName;
        QString original;
        QString result;
    };
    QPointer<HookTextModel> m_hookModel;
    QList<TranslationEntry> m_entries;
    OverlayAppearance m_appearance;
    QRectF m_appearanceZone{0.5, 0.88, 0.8, 0.5};

    bool m_previewActive = false;
    bool m_textDisplayEnabled = false;
    bool m_hiddenByHotkey = false;
    bool m_interactive = false;
    bool m_interactSupported = false;
};

#endif // OVERLAYCONTROLLER_H
