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

#ifndef OVERLAYCAPTURESERVER_H
#define OVERLAYCAPTURESERVER_H

#include <QObject>
#include <QMutex>
#include <QByteArray>
#include <QColor>
#include <QRectF>
#include <QStringList>
#include <QtGlobal>
#include <atomic>
#include <deque>
#include <thread>
#ifdef Q_OS_LINUX
#include "src/utils/overlay_protocol.h"
#endif

class OverlayCaptureServer : public QObject
{
    Q_OBJECT
public:
    explicit OverlayCaptureServer(QObject *parent = nullptr);
    ~OverlayCaptureServer() override;

    void setActive(bool active);
    void setFrameCaptureAllowed(bool allowed);
    void setText(const QString &source, const QString &text, bool visible);
    void setStyle(const QColor &textColor, const QColor &bgColor, float fontSize,
                 float zoneX, float zoneY, float zoneW, float zoneH, bool fontSizeAuto,
                 int cornerRadius, Qt::Alignment align,
                 int marginTop, int marginBottom, int marginLeft, int marginRight);
    void setFontPath(const QString &path);
    void setActiveClient(const QString &exe, quint32 pid = 0);

    // Ask the active game's hook for the mouse, so that the panel can be moved and resized in
    // the game, or give it back. Does nothing for a hook that cannot (see interactSupportedChanged)
    void setInteract(bool on);
    void acknowledgeSettings(quint32 pid, quint32 requestId);


    // What the controls in the game show: the state of the app (AT_OVERLAY_UI_* flags, the text
    // output speed) and the translation history. Only a hook with AT_OVERLAY_CAP_UI gets them
    void setUiState(quint8 flags, quint16 speedMs, quint8 showFlags, quint16 fontIndex, quint8 historyLimit,
                    quint8 editKeycode, quint8 editModifiers, quint8 menuScaleAuto,
                    quint8 menuScalePercent, const QString &locale);
    void setHistory(const QStringList &entries);
    void setFonts(const QStringList &names);

    // The text blocks of the hook (see capture_hooks_data): the records are made by the caller
    void setHooks(int mode, int burstMs, quint32 orderVersion, const QByteArray &records);

    // The OCR zone and the ignored area inside it, as fractions of the game's frame; a null
    // rectangle is none
    void setOcrZones(const QRectF &zone, const QRectF &ignore);

    // The pictures of the buttons (see overlayIconMasks()): count of size x size alpha masks
    void setIcons(const QByteArray &masks, int size);

    // The settings of the plugin, to be edited in the game: kind AT_OVERLAY_PLUGIN_OPEN or _CLOSE and
    // the records (see capture_plugin_data). Sent once, not kept: it is an act, not a state
    void showPluginSettings(int kind, const QByteArray &records);

public slots:
    void start();
    void stop();

signals:
    void clientListChanged(const QStringList &exeNames, const QList<quint32> &pids);
    void activeClientChanged(const QString &exe, quint32 pid);

    // The active game's hook can take the mouse (or there is no such game)
    void interactSupportedChanged(bool supported);
    // Whether the overlay has the mouse in the game, and why not when it does not
    // (AT_OVERLAY_INTERACT_*; a request is also ended by the user in the game)
    void interactChanged(bool interacting, int reason);
    // The user moved or resized the panel in the game (same meaning as in setStyle)
    void zoneEdited(float zoneX, float zoneY, float zoneW, float zoneH);
    // A button of the controls in the game was pressed (AT_OVERLAY_CMD_*, arguments of the command)
    void commandReceived(int command, float arg0, float arg1, float arg2, float arg3, quint32 pid, quint32 requestId, bool persistSettings);
    // Text the hook sent that does not fit a command (AT_OVERLAY_TEXT_*)
    void textEventReceived(int kind, const QByteArray &text);

private:
    enum class MessageKind { Control, Style, Font, Text, GpuFallback, SettingsAck, Interact, Ui, History, Fonts, Hooks, Ocr, Icons, Plugin };
    struct Outgoing {
        MessageKind kind;
        QByteArray data;
    };

    struct ClientSession {
        qintptr conn;
        QString exe;
        quint32 pid = 0;
        quint8 proto = 0;           // Protocol version reported by the hook
        quint8 caps = 0;            // AT_OVERLAY_CAP_*
        QByteArray rx;              // what the hook sent that is not a whole message yet
        std::deque<Outgoing> outbox;
        qsizetype frontOffset = 0;
        bool dead = false;
        bool gpuFallbackRequested = false;
#ifdef Q_OS_LINUX
        capture_gpu_texture_data gpuTexture{};
        uint64_t gpuTextureGeneration = 0;
        bool gpuFramePending = false;
        int gpuFds[4] = {-1, -1, -1, -1};
        QByteArray incomingGpuTexture;
        int incomingGpuFds[4] = {-1, -1, -1, -1};
        int incomingGpuFdCount = 0;
#endif
    };

    static ClientSession sessionFromHello(qintptr conn, const uint8_t *data, size_t size);
    static void closeConnection(qintptr conn);
    void enqueue(int index, MessageKind kind, QByteArray data);
    void flush(ClientSession &session);

    void sendControl(int index, bool capturing, bool allowFrameCapture);
    void sendText(int index);
    void sendHideText(int index);
    void sendStyle(int index);
    void sendFont(int index);
    void requestGpuFallback(int index);
    void requestForcedCpuFallback(int index);
    void sendInteract(int index, bool on);
    void sendUi(int index);
    void sendHistory(int index);
    void sendFonts(int index);
    void sendHooks(int index);
    void sendOcr(int index);
    void sendIcons(int index);
    void sendPlugin(int index);

    bool supportsInteract(int index) const;
    bool supportsUi(int index) const;
    void consumeEvents(int index, const char *data, qsizetype size);
    void endInteract(int reason);

    // Server thread only
    void addSession(const ClientSession &session);
    void removeSession(int index);
    void activate(int index);
    void pushAllTo(int index);
    void applySwitchRequest(bool sessionsChanged = false);
    void pushDirtyState();
    void closeAllSessions();
    void emitClientList();
#ifdef Q_OS_LINUX
    bool receiveClientData(ClientSession &session);
    void processGpuFrames();
    void releaseGpuTexture(ClientSession &session);
    uint8_t m_gpuDeviceUuid[16] = {};
    bool m_gpuDeviceUuidValid = false;
    uint64_t m_nextGpuTextureGeneration = 0;
#endif

    std::vector<ClientSession> m_sessions;
    int m_activeIndex = -1;

#ifdef Q_OS_WIN
    void winListenerLoop();
    void unblockListener();
    std::thread m_winListener;
    QMutex m_pendingMutex;
    std::vector<ClientSession> m_pendingSessions;
#elif defined(Q_OS_LINUX)
    bool acceptClient(int listenFd);
    int m_wakeFd = -1;
#endif

    void wakeServer();
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_active{true};
    std::atomic<bool> m_allowFrameCapture{false};
    std::atomic<bool> m_controlDirty{false};

    std::atomic<quint64> m_settingsAck{0};
    std::atomic<bool> m_interactWanted{false};
    std::atomic<bool> m_interactDirty{false};
    bool m_interactSupported = false; // server thread only

    QMutex m_switchLock;
    QString m_pendingActiveExe;
    quint32 m_pendingActivePid = 0;
    std::atomic<bool> m_switchRequested{false};

    QMutex m_textLock;
    QByteArray m_textSource;
    QByteArray m_textBody;
    bool m_textVisible = false;
    std::atomic<bool> m_textDirty{false};

    QMutex m_styleLock;
    QColor m_textColor{255, 255, 255, 255};
    QColor m_bgColor{0, 0, 0, 168};
    float m_fontSize = 0.0f;
    bool m_fontSizeAuto = false;
    int m_cornerRadius = 0;
    Qt::Alignment m_align = Qt::AlignHCenter;
    int m_marginTop = 0, m_marginBottom = 0, m_marginLeft = 0, m_marginRight = 0;
    float m_zoneX = 0.5f, m_zoneY = 0.88f, m_zoneW = 0.8f, m_zoneH = 0.5f;
    std::atomic<bool> m_styleDirty{false};

    QMutex m_fontLock;
    QByteArray m_fontPath;
    std::atomic<bool> m_fontDirty{false};

    std::atomic<quint8> m_uiFlags{0};
    std::atomic<quint16> m_uiSpeedMs{0};
    std::atomic<quint8> m_uiShowFlags{0};
    std::atomic<quint16> m_uiFontIndex{0xFFFF};
    std::atomic<quint8> m_uiHistoryLimit{10};
    std::atomic<quint8> m_uiMenuScaleAuto{1};
    std::atomic<quint8> m_uiMenuScalePercent{100};
    std::atomic<quint16> m_uiEditShortcut{0};
    QMutex m_uiLocaleLock;
    QByteArray m_uiLocale{"en_US"};
    std::atomic<bool> m_uiDirty{false};

    QMutex m_historyLock;
    QByteArray m_history;
    std::atomic<bool> m_historyDirty{false};

    QMutex m_fontsLock;
    QByteArray m_fonts;
    std::atomic<bool> m_fontsDirty{false};

    QMutex m_hooksLock;
    QByteArray m_hooksData; // the whole message, header included
    std::atomic<bool> m_hooksDirty{false};

    QMutex m_ocrLock;
    QByteArray m_ocrData; // the whole message
    std::atomic<bool> m_ocrDirty{false};

    QMutex m_iconsLock;
    QByteArray m_iconsData; // the whole message
    std::atomic<bool> m_iconsDirty{false};

    QMutex m_pluginLock;
    QByteArray m_pluginData; // the whole message, until it is sent
    std::atomic<bool> m_pluginDirty{false};
};

#endif // OVERLAYCAPTURESERVER_H
