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

#include "overlaycaptureserver.h"
#include "src/utils/overlay_protocol.h"
#include "src/utils/logger.h"

#include <cerrno>
#include <cstddef>
#include <cstring>

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(Q_OS_LINUX)
#define EGL_EGLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/eventfd.h>
#include <semaphore.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <poll.h>
#include <array>
#endif

OverlayCaptureServer::OverlayCaptureServer(QObject *parent)
    : QObject(parent)
{
#ifdef Q_OS_LINUX
    m_wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
#endif
}

OverlayCaptureServer::~OverlayCaptureServer()
{
    stop();
#ifdef Q_OS_LINUX
    if (m_wakeFd >= 0)
        close(m_wakeFd);
#endif
}

void OverlayCaptureServer::wakeServer()
{
#ifdef Q_OS_LINUX
    if (m_wakeFd < 0)
        return;
    int result;
    do {
        result = eventfd_write(m_wakeFd, 1);
    } while (result < 0 && errno == EINTR);
#endif
}

void OverlayCaptureServer::setActive(bool active)
{
    m_active = active;
    m_controlDirty = true;
}

void OverlayCaptureServer::setFrameCaptureAllowed(bool allowed)
{
    m_allowFrameCapture = allowed;
    m_controlDirty = true;
}

void OverlayCaptureServer::setText(const QString &source, const QString &text, bool visible)
{
    auto clampUtf8 = [](QByteArray &b, int max) {
        if (b.size() <= max) return;
        int n = max;
        while (n > 0 && (static_cast<unsigned char>(b[n]) & 0xC0) == 0x80) --n;
        b.truncate(n);
    };

    {
        QMutexLocker lk(&m_textLock);
        m_textSource = source.toUtf8();
        m_textBody   = text.toUtf8();
        clampUtf8(m_textSource, CAPTURE_TEXT_SRC_MAX);
        clampUtf8(m_textBody,   CAPTURE_TEXT_TEXT_MAX);
        m_textVisible = visible;
    }
    m_textDirty = true;
    wakeServer();
}

void OverlayCaptureServer::setStyle(const QColor &textColor, const QColor &bgColor, float fontSize,
                                    float zoneX, float zoneY, float zoneW, float zoneH, bool fontSizeAuto,
                                    int cornerRadius, Qt::Alignment align,
                                    int marginTop, int marginBottom, int marginLeft, int marginRight)
{
    {
        QMutexLocker lk(&m_styleLock);
        if (m_textColor == textColor && m_bgColor == bgColor && m_fontSize == fontSize &&
            m_zoneX == zoneX && m_zoneY == zoneY && m_zoneW == zoneW && m_zoneH == zoneH &&
            m_fontSizeAuto == fontSizeAuto && m_cornerRadius == cornerRadius && m_align == align &&
            m_marginTop == marginTop && m_marginBottom == marginBottom &&
            m_marginLeft == marginLeft && m_marginRight == marginRight)
            return;

        m_textColor = textColor;
        m_bgColor = bgColor;
        m_fontSize = fontSize;
        m_zoneX = zoneX; m_zoneY = zoneY; m_zoneW = zoneW; m_zoneH = zoneH;
        m_fontSizeAuto = fontSizeAuto;
        m_cornerRadius = cornerRadius;
        m_align = align;
        m_marginTop = marginTop; m_marginBottom = marginBottom;
        m_marginLeft = marginLeft; m_marginRight = marginRight;
    }
    m_styleDirty = true;
    wakeServer();
}

void OverlayCaptureServer::setFontPath(const QString &path)
{
    {
        QMutexLocker lk(&m_fontLock);
        const QByteArray fontPath = path.toUtf8().left(CAPTURE_FONT_PATH_MAX);
        if (m_fontPath == fontPath)
            return;
        m_fontPath = fontPath;
    }
    m_fontDirty = true;
    wakeServer();
}

void OverlayCaptureServer::setInteract(bool on)
{
    m_interactWanted = on;
    m_interactDirty = true;
}

void OverlayCaptureServer::setUiState(quint8 flags, quint16 speedMs, quint8 showFlags, quint16 fontIndex, quint8 historyLimit,
                                      quint8 editKeycode, quint8 editModifiers, quint8 menuScaleAuto,
                                      quint8 menuScalePercent, const QString &locale)
{
    const bool sameFlags = m_uiFlags.exchange(flags) == flags;
    const bool sameSpeed = m_uiSpeedMs.exchange(speedMs) == speedMs;
    const bool sameShow = m_uiShowFlags.exchange(showFlags) == showFlags;
    const bool sameFont = m_uiFontIndex.exchange(fontIndex) == fontIndex;
    const bool sameLimit = m_uiHistoryLimit.exchange(historyLimit) == historyLimit;
    const bool sameMenuScaleAuto = m_uiMenuScaleAuto.exchange(menuScaleAuto) == menuScaleAuto;
    const bool sameMenuScalePercent = m_uiMenuScalePercent.exchange(menuScalePercent) == menuScalePercent;
    const quint16 shortcut = quint16(editKeycode) | (quint16(editModifiers) << 8);
    const bool sameShortcut = m_uiEditShortcut.exchange(shortcut) == shortcut;
    const QByteArray localeBytes = locale.toUtf8().left(15);
    bool sameLocale;
    {
        QMutexLocker lk(&m_uiLocaleLock);
        sameLocale = m_uiLocale == localeBytes;
        if (!sameLocale)
            m_uiLocale = localeBytes;
    }
    const bool same = sameFlags && sameSpeed && sameShow && sameFont && sameLimit && sameMenuScaleAuto &&
                      sameMenuScalePercent && sameShortcut && sameLocale;
    if (!same) {
        m_uiDirty = true;
        wakeServer();
    }
}

void OverlayCaptureServer::setFonts(const QStringList &names)
{
    QByteArray joined;
    for (const QString &name : names) {
        QByteArray entry = name.toUtf8();
        const qsizetype need = entry.size() + (joined.isEmpty() ? 0 : 1);
        if (joined.size() + need > CAPTURE_FONTS_TEXT_MAX) {
            break;
        }
        if (!joined.isEmpty()) {
            joined.append(AT_OVERLAY_HISTORY_SEPARATOR);
        }
        joined.append(entry);
    }
    {
        QMutexLocker lk(&m_fontsLock);
        if (m_fonts == joined)
            return;

        m_fonts = joined;
    }
    m_fontsDirty = true;
}

void OverlayCaptureServer::setHooks(int mode, int burstMs, quint32 orderVersion, const QByteArray &records)
{
    capture_hooks_data hdr{};
    hdr.type = CAPTURE_HOOKS_DATA_TYPE;
    hdr.mode = (uint8_t)qBound(0, mode, 255);
    hdr.burst_ms = (uint16_t)qBound(0, burstMs, 65535);
    hdr.order_version = orderVersion;
    hdr.text_len = (uint32_t)qMin<qsizetype>(records.size(), CAPTURE_HOOKS_TEXT_MAX);

    QByteArray message((const char*)&hdr, CAPTURE_HOOKS_DATA_HEADER_SIZE);
    message.append(records.constData(), hdr.text_len);
    {
        QMutexLocker lk(&m_hooksLock);
        if (m_hooksData == message)
            return;

        m_hooksData = message;
    }
    m_hooksDirty = true;
    wakeServer();
}

void OverlayCaptureServer::setOcrZones(const QRectF &zone, const QRectF &ignore)
{
    capture_ocr_data msg{};
    msg.type = CAPTURE_OCR_DATA_TYPE;
    if (!zone.isNull()) {
        msg.flags |= AT_OVERLAY_OCR_HAS_ZONE;
        msg.zone[0] = float(zone.x()); msg.zone[1] = float(zone.y());
        msg.zone[2] = float(zone.width()); msg.zone[3] = float(zone.height());
    }
    if (!ignore.isNull()) {
        msg.flags |= AT_OVERLAY_OCR_HAS_IGNORE;
        msg.ignore[0] = float(ignore.x()); msg.ignore[1] = float(ignore.y());
        msg.ignore[2] = float(ignore.width()); msg.ignore[3] = float(ignore.height());
    }

    const QByteArray message((const char*)&msg, sizeof(msg));
    {
        QMutexLocker lk(&m_ocrLock);
        if (m_ocrData == message)
            return;

        m_ocrData = message;
    }
    m_ocrDirty = true;
}

void OverlayCaptureServer::setIcons(const QByteArray &masks, int size)
{
    capture_icons_data hdr{};
    hdr.type = CAPTURE_ICONS_DATA_TYPE;
    hdr.size = (uint8_t)size;
    hdr.count = (uint8_t)(size > 0 ? masks.size() / (size * size) : 0);
    hdr.data_len = (uint32_t)masks.size();
    if (hdr.data_len > CAPTURE_ICONS_DATA_MAX)
        return;

    QByteArray message((const char*)&hdr, CAPTURE_ICONS_DATA_HEADER_SIZE);
    message.append(masks);
    {
        QMutexLocker lk(&m_iconsLock);
        m_iconsData = message;
    }
    m_iconsDirty = true;
}

void OverlayCaptureServer::showPluginSettings(int kind, const QByteArray &records)
{
    capture_plugin_data hdr{};
    hdr.type = CAPTURE_PLUGIN_DATA_TYPE;
    hdr.kind = (uint8_t)kind;
    hdr.text_len = (uint32_t)qMin<qsizetype>(records.size(), CAPTURE_PLUGIN_TEXT_MAX);

    QByteArray message((const char*)&hdr, CAPTURE_PLUGIN_DATA_HEADER_SIZE);
    message.append(records.constData(), hdr.text_len);
    {
        QMutexLocker lk(&m_pluginLock);
        m_pluginData = message;
    }
    m_pluginDirty = true;
}

void OverlayCaptureServer::setHistory(const QStringList &entries)
{
    QByteArray joined;
    for (int i = entries.size() - 1; i >= 0; --i) {
        QByteArray entry = entries.at(i).toUtf8();
        const qsizetype need = entry.size() + (joined.isEmpty() ? 0 : 1);
        if (joined.size() + need > CAPTURE_HISTORY_TEXT_MAX)
            break;
        if (!joined.isEmpty())
            joined.prepend(AT_OVERLAY_HISTORY_SEPARATOR);
        joined.prepend(entry);
    }
    {
        QMutexLocker lk(&m_historyLock);
        if (m_history == joined)
            return;

        m_history = joined;
    }
    m_historyDirty = true;
}

void OverlayCaptureServer::setActiveClient(const QString &exe, quint32 pid)
{
    {
        QMutexLocker lk(&m_switchLock);
        m_pendingActiveExe = exe;
        m_pendingActivePid = pid;
    }
    m_switchRequested = true;
}

void OverlayCaptureServer::stop()
{
    m_running = false;
    wakeServer();
}

// ===============================================================
// Wire messages
// ===============================================================

OverlayCaptureServer::ClientSession OverlayCaptureServer::sessionFromHello(qintptr conn, const uint8_t *data, size_t size)
{
    ClientSession session{conn, QString(), 0};
    if (size >= CAPTURE_CLIENT_DATA_SIZE && data[0] == CAPTURE_CLIENT_DATA_TYPE) {
        capture_client_data hello;
        std::memcpy(&hello, data, sizeof(hello));
        char exe[sizeof(hello.exe) + 1] = {0};
        std::memcpy(exe, hello.exe, sizeof(hello.exe));
        session.exe = QString::fromUtf8(exe);
        session.pid = hello.pid;
        session.proto = hello.proto;
        session.caps = hello.caps;
    }
    return session;
}

void OverlayCaptureServer::closeConnection(qintptr conn)
{
#ifdef Q_OS_WIN
    CloseHandle((HANDLE)conn);
#elif defined(Q_OS_LINUX)
    close((int)conn);
#endif
}

void OverlayCaptureServer::enqueue(int index, MessageKind kind, QByteArray data)
{
    ClientSession &session = m_sessions[index];
    auto it = session.outbox.begin();
    if (it != session.outbox.end() && session.frontOffset > 0) ++it;

    if (kind != MessageKind::SettingsAck) {
        for (auto queued = it; queued != session.outbox.end(); ++queued) {
            if (queued->kind == MessageKind::SettingsAck)
                it = queued + 1;
        }
    }
    while (it != session.outbox.end()) {
        if (it->kind == kind) it = session.outbox.erase(it);
        else ++it;
    }
    session.outbox.push_back({kind, std::move(data)});
    flush(session);
}

void OverlayCaptureServer::flush(ClientSession &session)
{
    while (!session.dead && !session.outbox.empty()) {
        const QByteArray &data = session.outbox.front().data;
        const char *ptr = data.constData() + session.frontOffset;
        const qsizetype left = data.size() - session.frontOffset;
#ifdef Q_OS_WIN
        DWORD wrote = 0;
        if (!WriteFile((HANDLE)session.conn, ptr, (DWORD)left, &wrote, nullptr)) {
            session.dead = true;
            return;
        }
        if (wrote == 0) return;
#elif defined(Q_OS_LINUX)
        const ssize_t wrote = send((int)session.conn, ptr, (size_t)left, MSG_NOSIGNAL);
        if (wrote < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) session.dead = true;
            return;
        }
#else
        return;
#endif
        session.frontOffset += (qsizetype)wrote;
        if (session.frontOffset < data.size()) return;
        session.outbox.pop_front();
        session.frontOffset = 0;
    }
}

void OverlayCaptureServer::sendControl(int index, bool capturing, bool allowFrameCapture)
{
    capture_control_data msg{};
    msg.capturing = capturing ? 1 : 0;
    msg.allow_frame_capture = allowFrameCapture ? 1 : 0;
    if (!allowFrameCapture)
        m_sessions[index].gpuFallbackRequested = false;
#ifdef Q_OS_LINUX
    msg.device_uuid_valid = m_gpuDeviceUuidValid ? 1 : 0;
    std::memcpy(msg.device_uuid, m_gpuDeviceUuid, sizeof(msg.device_uuid));
#endif
    enqueue(index, MessageKind::Control, QByteArray((const char*)&msg, sizeof(msg)));
}

void OverlayCaptureServer::sendText(int index)
{
    QByteArray src, body;
    bool visible;
    {
        QMutexLocker lk(&m_textLock);
        src = m_textSource;
        body = m_textBody;
        visible = m_textVisible;
    }

    capture_text_data hdr{};
    hdr.type = CAPTURE_TEXT_DATA_TYPE;
    hdr.visible = visible ? 1 : 0;
    hdr.src_len = (uint32_t)src.size();
    hdr.text_len = (uint32_t)body.size();

    QByteArray buf((const char*)&hdr, CAPTURE_TEXT_DATA_HEADER_SIZE);
    buf.append(src);
    buf.append(body);
    enqueue(index, MessageKind::Text, std::move(buf));
}

void OverlayCaptureServer::sendHideText(int index)
{
    capture_text_data hdr{};
    hdr.type = CAPTURE_TEXT_DATA_TYPE;
    enqueue(index, MessageKind::Text, QByteArray((const char*)&hdr, CAPTURE_TEXT_DATA_HEADER_SIZE));
}

void OverlayCaptureServer::sendStyle(int index)
{
    auto toRgba = [](const QColor &c) -> uint32_t {
        return (uint32_t(c.red()) << 24) | (uint32_t(c.green()) << 16) | (uint32_t(c.blue()) << 8) | uint32_t(c.alpha());
    };

    capture_style_data msg{};
    msg.type = CAPTURE_STYLE_DATA_TYPE;
    {
        QMutexLocker lk(&m_styleLock);
        msg.align = (m_align & Qt::AlignRight) ? 2 : (m_align & Qt::AlignHCenter) ? 1 : 0;
        msg.text_color = toRgba(m_textColor);
        msg.bg_color = toRgba(m_bgColor);
        msg.font_size = m_fontSize;
        msg.zone_x = m_zoneX; msg.zone_y = m_zoneY; msg.zone_w = m_zoneW; msg.zone_h = m_zoneH;
        msg.font_size_auto = m_fontSizeAuto ? 1 : 0;
        msg.corner_radius = (uint8_t)qBound(0, m_cornerRadius, 64);
        msg.margin_top = (uint8_t)qBound(0, m_marginTop, 64);
        msg.margin_bottom = (uint8_t)qBound(0, m_marginBottom, 64);
        msg.margin_left = (uint8_t)qBound(0, m_marginLeft, 64);
        msg.margin_right = (uint8_t)qBound(0, m_marginRight, 64);
    }
    enqueue(index, MessageKind::Style, QByteArray((const char*)&msg, sizeof(msg)));
}

void OverlayCaptureServer::sendInteract(int index, bool on)
{
    capture_interact_data msg{};
    msg.type = CAPTURE_INTERACT_DATA_TYPE;
    msg.on = on ? 1 : 0;
    enqueue(index, MessageKind::Interact, QByteArray((const char*)&msg, sizeof(msg)));
}

void OverlayCaptureServer::sendUi(int index)
{
    capture_ui_data msg{};
    msg.type = CAPTURE_UI_DATA_TYPE;
    msg.flags = m_uiFlags;
    msg.speed_ms = m_uiSpeedMs;
    msg.show_flags = m_uiShowFlags;
    msg.font_index = m_uiFontIndex;
    msg.history_limit = m_uiHistoryLimit;
    msg.menu_scale_auto = m_uiMenuScaleAuto;
    msg.menu_scale_percent = m_uiMenuScalePercent;
    const quint16 shortcut = m_uiEditShortcut.load();
    msg.edit_keycode = shortcut & 0xff;
    msg.edit_modifiers = shortcut >> 8;
    {
        QMutexLocker lk(&m_uiLocaleLock);
        std::memcpy(msg.locale, m_uiLocale.constData(), size_t(m_uiLocale.size()));
    }
    enqueue(index, MessageKind::Ui, QByteArray((const char*)&msg, sizeof(msg)));
}

void OverlayCaptureServer::sendHistory(int index)
{
    QByteArray text;
    {
        QMutexLocker lk(&m_historyLock);
        text = m_history;
    }
    capture_history_data hdr{};
    hdr.type = CAPTURE_HISTORY_DATA_TYPE;
    hdr.text_len = (uint32_t)text.size();

    QByteArray buf((const char*)&hdr, CAPTURE_HISTORY_DATA_HEADER_SIZE);
    buf.append(text);
    enqueue(index, MessageKind::History, std::move(buf));
}

void OverlayCaptureServer::sendHooks(int index)
{
    QByteArray message;
    {
        QMutexLocker lk(&m_hooksLock);
        message = m_hooksData;
    }
    if (message.isEmpty())
        return;

    enqueue(index, MessageKind::Hooks, std::move(message));
}

void OverlayCaptureServer::sendOcr(int index)
{
    QByteArray message;
    {
        QMutexLocker lk(&m_ocrLock);
        message = m_ocrData;
    }
    if (message.isEmpty())
        return;

    enqueue(index, MessageKind::Ocr, std::move(message));
}

void OverlayCaptureServer::sendIcons(int index)
{
    QByteArray message;
    {
        QMutexLocker lk(&m_iconsLock);
        message = m_iconsData;
    }
    if (message.isEmpty())
        return;

    enqueue(index, MessageKind::Icons, std::move(message));
}

void OverlayCaptureServer::sendPlugin(int index)
{
    QByteArray message;
    {
        QMutexLocker lk(&m_pluginLock);
        message = m_pluginData;
    }
    if (!message.isEmpty())
        enqueue(index, MessageKind::Plugin, std::move(message));
}

void OverlayCaptureServer::sendFonts(int index)
{
    QByteArray text;
    {
        QMutexLocker lk(&m_fontsLock);
        text = m_fonts;
    }
    capture_fonts_data hdr{};
    hdr.type = CAPTURE_FONTS_DATA_TYPE;
    hdr.text_len = (uint32_t)text.size();

    QByteArray buf((const char*)&hdr, CAPTURE_FONTS_DATA_HEADER_SIZE);
    buf.append(text);
    enqueue(index, MessageKind::Fonts, std::move(buf));
}

bool OverlayCaptureServer::supportsInteract(int index) const
{
    return index >= 0 && index < (int)m_sessions.size() &&
           m_sessions[index].proto >= AT_OVERLAY_PROTO_VERSION &&
           (m_sessions[index].caps & AT_OVERLAY_CAP_INTERACT) != 0;
}

bool OverlayCaptureServer::supportsUi(int index) const
{
    return index >= 0 && index < (int)m_sessions.size() &&
           m_sessions[index].proto >= AT_OVERLAY_PROTO_VERSION &&
           (m_sessions[index].caps & AT_OVERLAY_CAP_UI) != 0;
}

void OverlayCaptureServer::endInteract(int reason)
{
    if (m_interactWanted.exchange(false) || reason != AT_OVERLAY_INTERACT_NONE)
        emit interactChanged(false, reason == AT_OVERLAY_INTERACT_NONE
                                        ? AT_OVERLAY_INTERACT_CLOSED : reason);
}

// What the hook says: whole messages of CAPTURE_EVENT_DATA_SIZE bytes
void OverlayCaptureServer::consumeEvents(int index, const char *data, qsizetype size)
{
    ClientSession &session = m_sessions[index];
    session.rx.append(data, size);

    while (!session.rx.isEmpty()) {
        if (uint8_t(session.rx.at(0)) == CAPTURE_TEXT_EVENT_TYPE) {
            if (session.rx.size() < CAPTURE_TEXT_EVENT_HEADER_SIZE)
                break;
            capture_text_event header;
            std::memcpy(&header, session.rx.constData(), sizeof(header));
            if (header.text_len > CAPTURE_TEXT_EVENT_MAX) {
                Log(Logger::Level::Warning, QString("[Overlay] A message of %1 bytes from %2 is too large, dropping the connection").arg(header.text_len).arg(session.exe));
                session.dead = true;
                return;
            }
            const qsizetype total = CAPTURE_TEXT_EVENT_HEADER_SIZE + qsizetype(header.text_len);
            if (session.rx.size() < total)
                break;
            const QByteArray text = session.rx.mid(CAPTURE_TEXT_EVENT_HEADER_SIZE, header.text_len);
            session.rx.remove(0, total);
            if (index == m_activeIndex)
                emit textEventReceived(header.kind, text);
            continue;
        }

        if (session.rx.size() < CAPTURE_EVENT_DATA_SIZE)
            break;
        capture_event_data ev;
        std::memcpy(&ev, session.rx.constData(), sizeof(ev));
        session.rx.remove(0, CAPTURE_EVENT_DATA_SIZE);

        if (ev.type != CAPTURE_EVENT_DATA_TYPE) {
            Log(Logger::Level::Warning, QString("[Overlay] Unknown message type %1 from %2, dropping it").arg(ev.type).arg(session.exe));
            session.dead = true;
            return;
        }
        if (index != m_activeIndex) continue; // Ignore events from inactive games

        if (ev.kind == AT_OVERLAY_EVENT_INTERACT) {
            if (ev.interacting) {
                emit interactChanged(true, AT_OVERLAY_INTERACT_NONE);
            } else if (ev.reason == AT_OVERLAY_INTERACT_CLOSED || ev.reason == AT_OVERLAY_INTERACT_NO_WINDOW) {
                // End the request if editing closed or the game window is unavailable
                m_interactWanted = false;
                emit interactChanged(false, ev.reason);
            } else {
                // Report the current state and leave the editing request active
                emit interactChanged(false, ev.reason);
            }
        } else if (ev.kind == AT_OVERLAY_EVENT_ZONE) {
            emit zoneEdited(ev.zone_x, ev.zone_y, ev.zone_w, ev.zone_h);
        } else if (ev.kind == AT_OVERLAY_EVENT_COMMAND) {
            emit commandReceived(ev.reason, ev.zone_x, ev.zone_y, ev.zone_w, ev.zone_h, session.pid, ev.request_id, ev.persist_settings == 1);
        }
    }
}

void OverlayCaptureServer::sendFont(int index)
{
    QByteArray path;
    {
        QMutexLocker lk(&m_fontLock);
        path = m_fontPath;
    }

    capture_font_data hdr{};
    hdr.type = CAPTURE_FONT_DATA_TYPE;
    hdr.path_len = (uint32_t)path.size();

    QByteArray buf((const char*)&hdr, CAPTURE_FONT_DATA_HEADER_SIZE);
    buf.append(path);
    enqueue(index, MessageKind::Font, std::move(buf));
}

// ===============================================================
// Sessions (server thread)
// ===============================================================

void OverlayCaptureServer::addSession(const ClientSession &session)
{
    Log(Logger::Level::Info, QString("[Overlay] Game connected: %1").arg(session.exe));

    for (int i = 0; i < (int)m_sessions.size(); ++i) {
        if (m_sessions[i].exe == session.exe && m_sessions[i].pid == session.pid) {
#ifdef Q_OS_LINUX
            releaseGpuTexture(m_sessions[i]);
#endif
            closeConnection(m_sessions[i].conn);
            m_sessions[i].conn = session.conn;
            m_sessions[i].proto = session.proto;
            m_sessions[i].caps = session.caps;
            m_sessions[i].rx.clear();
            m_sessions[i].outbox.clear();
            m_sessions[i].frontOffset = 0;
            m_sessions[i].dead = false;
            m_sessions[i].gpuFallbackRequested = false;
            if (i == m_activeIndex) {
                endInteract(AT_OVERLAY_INTERACT_NONE); // a hook that came back starts from the game's mouse
                const bool supported = supportsInteract(i);
                if (supported != m_interactSupported) {
                    m_interactSupported = supported;
                    emit interactSupportedChanged(supported);
                }
                pushAllTo(i);
            }
            emitClientList();
            return;
        }
    }

    m_sessions.push_back(session);
    applySwitchRequest(true);
    emitClientList();
}

void OverlayCaptureServer::removeSession(int index)
{
    Log(Logger::Level::Info, QString("[Overlay] Game disconnected: %1").arg(m_sessions[index].exe));
#ifdef Q_OS_LINUX
    releaseGpuTexture(m_sessions[index]);
#endif
    if (index == m_activeIndex) {
        endInteract(AT_OVERLAY_INTERACT_NONE);
        if (m_interactSupported) {
            m_interactSupported = false;
            emit interactSupportedChanged(false);
        }
    }
    closeConnection(m_sessions[index].conn);
    m_sessions.erase(m_sessions.begin() + index);

    if (index == m_activeIndex) {
        m_activeIndex = -1;
        emit activeClientChanged(QString(), 0);
    } else if (index < m_activeIndex) {
        --m_activeIndex;
    }
    applySwitchRequest(true);
    emitClientList();
}

void OverlayCaptureServer::activate(int index)
{
    if (index == m_activeIndex) return;

    if (m_activeIndex >= 0) {
        if (supportsInteract(m_activeIndex)) sendInteract(m_activeIndex, false);
        sendHideText(m_activeIndex);
        sendControl(m_activeIndex, false, false);
    }
    endInteract(AT_OVERLAY_INTERACT_NONE);

    m_activeIndex = index;
    const bool supported = supportsInteract(index);
    if (supported != m_interactSupported) {
        m_interactSupported = supported;
        emit interactSupportedChanged(supported);
    }
    if (index < 0) {
        emit activeClientChanged(QString(), 0);
        return;
    }
    pushAllTo(index);
    emit activeClientChanged(m_sessions[index].exe, m_sessions[index].pid);
}

void OverlayCaptureServer::pushAllTo(int index)
{
    sendControl(index, m_active, m_allowFrameCapture);
    sendStyle(index);
    sendFont(index);
    sendText(index);
    requestForcedCpuFallback(index);
    if (supportsUi(index)) {
        sendUi(index);
        sendHistory(index);
        sendFonts(index);
        sendHooks(index);
        sendOcr(index);
        sendIcons(index);
    }
}

void OverlayCaptureServer::applySwitchRequest(bool sessionsChanged)
{
    if (!m_switchRequested.exchange(false) && !sessionsChanged) return;

    QString target;
    quint32 targetPid = 0;
    {
        QMutexLocker lk(&m_switchLock);
        target = m_pendingActiveExe;
        targetPid = m_pendingActivePid;
    }

#ifdef Q_OS_WIN
    constexpr auto nameCase = Qt::CaseInsensitive;
#else
    constexpr auto nameCase = Qt::CaseSensitive;
#endif
    int matchingGame = -1;
    if (!target.isEmpty()) {
        for (int i = 0; i < (int)m_sessions.size(); ++i) {
            if (m_sessions[i].exe.compare(target, nameCase) != 0) continue;
            if (targetPid == 0 || m_sessions[i].pid == targetPid) {
                activate(i);
                return;
            }
            if (matchingGame < 0) matchingGame = i;
        }
    }
    activate(matchingGame);
}

void OverlayCaptureServer::acknowledgeSettings(quint32 pid, quint32 requestId)
{
    m_settingsAck.store((quint64(pid) << 32) | requestId);
    wakeServer();
}

void OverlayCaptureServer::pushDirtyState()
{
    if (m_activeIndex < 0) return;

    const quint64 settingsAck = m_settingsAck.exchange(0);

    if (m_controlDirty.exchange(false)) {
        sendControl(m_activeIndex, m_active, m_allowFrameCapture);
        requestForcedCpuFallback(m_activeIndex);
    }
    if (m_styleDirty.exchange(false)) sendStyle(m_activeIndex);
    if (m_fontDirty.exchange(false)) sendFont(m_activeIndex);
    if (m_textDirty.exchange(false)) sendText(m_activeIndex);
    if (supportsUi(m_activeIndex)) {
        if (m_uiDirty.exchange(false)) sendUi(m_activeIndex);
        if (m_historyDirty.exchange(false)) sendHistory(m_activeIndex);
        if (m_fontsDirty.exchange(false)) sendFonts(m_activeIndex);
        if (m_hooksDirty.exchange(false)) sendHooks(m_activeIndex);
        if (m_ocrDirty.exchange(false)) sendOcr(m_activeIndex);
        if (m_iconsDirty.exchange(false)) sendIcons(m_activeIndex);
        if (m_pluginDirty.exchange(false)) sendPlugin(m_activeIndex);   // once: not part of what a game that comes later is told
    }

    if (settingsAck && quint32(settingsAck >> 32) == m_sessions[m_activeIndex].pid) {
        const capture_settings_ack ack{CAPTURE_SETTINGS_ACK_TYPE, {}, quint32(settingsAck)};
        enqueue(m_activeIndex, MessageKind::SettingsAck,
                QByteArray(reinterpret_cast<const char *>(&ack), sizeof(ack)));
    }

    if (m_interactDirty.exchange(false)) {
        const bool wanted = m_interactWanted;
        if (supportsInteract(m_activeIndex)) {
            sendInteract(m_activeIndex, wanted);
        } else if (wanted) {
            // Report refusal when the active hook does not advertise mouse control
            m_interactWanted = false;
            emit interactChanged(false, AT_OVERLAY_INTERACT_REFUSED);
        }
    }
}

void OverlayCaptureServer::closeAllSessions()
{
    if (m_sessions.empty()) return;

    for (ClientSession &s : m_sessions) {
#ifdef Q_OS_LINUX
        releaseGpuTexture(s);
#endif
        closeConnection(s.conn);
    }
    m_sessions.clear();
    m_activeIndex = -1;
    emit clientListChanged({}, {});
    emit activeClientChanged(QString(), 0);
}

void OverlayCaptureServer::emitClientList()
{
    QStringList names;
    QList<quint32> pids;
    for (const ClientSession &s : m_sessions) { names << s.exe; pids << s.pid; }
    emit clientListChanged(names, pids);
}

void OverlayCaptureServer::requestGpuFallback(int index)
{
    if (index < 0 || index >= (int)m_sessions.size()) return;
    ClientSession &session = m_sessions[index];
    if (session.gpuFallbackRequested) return;

    const uint8_t type = CAPTURE_GPU_FALLBACK_DATA_TYPE;
    session.gpuFallbackRequested = true;
    enqueue(index, MessageKind::GpuFallback, QByteArray((const char *)&type, 1));
#ifdef Q_OS_LINUX
    for (int &fd : session.gpuFds) {
        if (fd >= 0) close(fd);
        fd = -1;
    }
#endif
    Log(Logger::Level::Info,
        QString("[Overlay] Requested CPU readback for %1").arg(session.exe));
}

void OverlayCaptureServer::requestForcedCpuFallback(int index)
{
    if (!m_allowFrameCapture ||
        qEnvironmentVariableIntValue("AT_OVERLAY_FORCE_CPU_CAPTURE") == 0)
        return;

    requestGpuFallback(index);
}

// ===============================================================
// Platform transport
// ===============================================================

#ifdef Q_OS_WIN

void OverlayCaptureServer::winListenerLoop()
{
    while (m_running) {
        HANDLE pipe = CreateNamedPipeA(
            AT_OVERLAY_CAPTURE_PIPE,
            PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES, 256 * 1024, 256 * 1024, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) {
            Log(Logger::Level::Warning, QString("[Overlay] CreateNamedPipe failed: %1").arg(GetLastError()));
            Sleep(500);
            continue;
        }

        const bool connected = ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED;
        if (!m_running) { CloseHandle(pipe); break; }
        if (!connected) { CloseHandle(pipe); continue; }

        uint8_t buf[256];
        DWORD got = 0;
        if (!ReadFile(pipe, buf, sizeof(buf), &got, nullptr) || got < 1) {
            CloseHandle(pipe);
            continue;
        }

        DWORD mode = PIPE_READMODE_MESSAGE | PIPE_NOWAIT;
        SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);

        QMutexLocker lk(&m_pendingMutex);
        m_pendingSessions.push_back(sessionFromHello((qintptr)pipe, buf, got));
    }
}

void OverlayCaptureServer::unblockListener()
{
    HANDLE h = CreateFileA(AT_OVERLAY_CAPTURE_PIPE, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}

void OverlayCaptureServer::start()
{
    if (m_running.exchange(true)) return;

    Log(Logger::Level::Info, QString("[Overlay] Capture server listening on %1").arg(AT_OVERLAY_CAPTURE_PIPE));
    m_winListener = std::thread(&OverlayCaptureServer::winListenerLoop, this);

    // Read a complete text event per tick; 256-byte chunks add seconds of latency
    // to large plugin settings while the loop sleeps between reads
    uint8_t buf[CAPTURE_TEXT_EVENT_HEADER_SIZE + CAPTURE_TEXT_EVENT_MAX];
    while (m_running) {
        std::vector<ClientSession> arrived;
        {
            QMutexLocker lk(&m_pendingMutex);
            arrived.swap(m_pendingSessions);
        }
        for (const ClientSession &s : arrived) addSession(s);

        applySwitchRequest();

        for (int i = (int)m_sessions.size() - 1; i >= 0; --i) {
            const HANDLE h = (HANDLE)m_sessions[i].conn;
            DWORD avail = 0, got = 0;
            flush(m_sessions[i]);
            bool dead = m_sessions[i].dead || !PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr);
            if (!dead && avail > 0) {
                const bool complete = ReadFile(h, buf, sizeof(buf), &got, nullptr);
                const DWORD error = complete ? ERROR_SUCCESS : GetLastError();
                // Message-mode pipes return valid partial data with ERROR_MORE_DATA
                // consumeEvents retains it until the rest of the message arrives
                if (complete || error == ERROR_MORE_DATA) {
                    if (got > 0) consumeEvents(i, (const char *)buf, (qsizetype)got);
                } else if (error != ERROR_NO_DATA) {
                    dead = true;
                }
                if (m_sessions[i].dead) dead = true;
            }
            if (dead) removeSession(i);
        }

        pushDirtyState();
        Sleep(30);
    }

    unblockListener();
    if (m_winListener.joinable()) m_winListener.join();

    {
        QMutexLocker lk(&m_pendingMutex);
        for (const ClientSession &s : m_pendingSessions) closeConnection(s.conn);
        m_pendingSessions.clear();
    }
    closeAllSessions();
    Log(Logger::Level::Info, "[Overlay] Capture server stopped");
}

#elif defined(Q_OS_LINUX)

namespace {

bool bindAbstractSocket(int sock)
{
    struct sockaddr_un addr = {};
    addr.sun_family = AF_UNIX;
    const char *name = AT_OVERLAY_CAPTURE_SOCKET;
    const size_t nameLen = std::strlen(name);
    addr.sun_path[0] = '\0';
    std::memcpy(&addr.sun_path[1], name, nameLen);
    const socklen_t addrLen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + nameLen);
    return ::bind(sock, (struct sockaddr *)&addr, addrLen) == 0;
}

} // namespace

bool OverlayCaptureServer::acceptClient(int listenFd)
{
    const int clientFd = accept4(listenFd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (clientFd < 0) return false;

    uint8_t buf[CAPTURE_CLIENT_DATA_SIZE];
    size_t received = 0;
    for (int tries = 0; tries < 20 && m_running; ++tries) {
        struct pollfd pfd{clientFd, POLLIN, 0};
        if (poll(&pfd, 1, 100) <= 0) continue;
        const ssize_t n = recv(clientFd, buf + received, sizeof(buf) - received, 0);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) continue;
        if (n <= 0) break;
        received += (size_t)n;
        if (received == sizeof(buf)) {
            addSession(sessionFromHello((qintptr)clientFd, buf, received));
            return true;
        }
    }
    close(clientFd);
    return false;
}

void OverlayCaptureServer::releaseGpuTexture(ClientSession &session)
{
    session.gpuFramePending = false;
    for (int &fd : session.gpuFds) {
        if (fd >= 0) close(fd);
        fd = -1;
    }
    session.gpuTexture = {};
    for (int &fd : session.incomingGpuFds) {
        if (fd >= 0) close(fd);
        fd = -1;
    }
    session.incomingGpuFdCount = 0;
    session.incomingGpuTexture.clear();
}

bool OverlayCaptureServer::receiveClientData(ClientSession &session)
{
    uint8_t buf[CAPTURE_GPU_TEXTURE_DATA_SIZE];
    char control[CMSG_SPACE(sizeof(int) * 4)] = {};
    size_t remaining = session.incomingGpuTexture.isEmpty() ? 1
                                                                  : CAPTURE_GPU_TEXTURE_DATA_SIZE
                                                                  - (size_t)session.incomingGpuTexture.size();
    if (!session.rx.isEmpty()) {
        const bool text = uint8_t(session.rx[0]) == CAPTURE_TEXT_EVENT_TYPE;
        size_t messageSize = text ? CAPTURE_TEXT_EVENT_HEADER_SIZE : CAPTURE_EVENT_DATA_SIZE;
        if (text && session.rx.size() >= CAPTURE_TEXT_EVENT_HEADER_SIZE) {
            capture_text_event header{};
            std::memcpy(&header, session.rx.constData(), sizeof(header));
            if (header.text_len > CAPTURE_TEXT_EVENT_MAX)
                return false;
            messageSize += header.text_len;
        }
        remaining = std::min(sizeof(buf), messageSize - size_t(session.rx.size()));
    }
    struct iovec io{buf, remaining};
    struct msghdr msg{};
    msg.msg_iov = &io;
    msg.msg_iovlen = 1;
    msg.msg_control = control;
    msg.msg_controllen = sizeof(control);
    const ssize_t n = recvmsg((int)session.conn, &msg, MSG_CMSG_CLOEXEC);
    if (n == 0) return false;
    if (n < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;

    for (cmsghdr *cmsg = CMSG_FIRSTHDR(&msg); cmsg; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
        if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS) continue;
        if (cmsg->cmsg_len < CMSG_LEN(0)) return false;
        const int count = (int)((cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int));
        const int *fds = reinterpret_cast<const int *>(CMSG_DATA(cmsg));
        for (int i = 0; i < count; ++i) {
            if (session.incomingGpuFdCount < 4)
                session.incomingGpuFds[session.incomingGpuFdCount++] = fds[i];
            else close(fds[i]);
        }
    }
    if (msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) return false;

    if (!session.rx.isEmpty() || (session.incomingGpuTexture.isEmpty() &&
        (buf[0] == CAPTURE_EVENT_DATA_TYPE || buf[0] == CAPTURE_TEXT_EVENT_TYPE))) {
        if (session.incomingGpuFdCount != 0)
            return false;
        const int index = int(&session - m_sessions.data());
        consumeEvents(index, reinterpret_cast<const char *>(buf), n);
        return !session.dead;
    }

    if (session.incomingGpuTexture.isEmpty() && buf[0] == CAPTURE_GPU_READY_DATA_TYPE) {
        if (session.incomingGpuFdCount != 0) return false;
        session.gpuFramePending = m_activeIndex >= 0 &&
            &session == &m_sessions[m_activeIndex] && session.gpuTexture.nfd != 0;
        return true;
    }
    session.incomingGpuTexture.append(reinterpret_cast<const char *>(buf), n);
    if ((uint8_t)session.incomingGpuTexture[0] != CAPTURE_GPU_TEXTURE_DATA_TYPE) return false;
    if (session.incomingGpuTexture.size() < CAPTURE_GPU_TEXTURE_DATA_SIZE) return true;

    capture_gpu_texture_data texture{};
    std::memcpy(&texture, session.incomingGpuTexture.constData(), sizeof(texture));
    if (texture.nfd < 1 || texture.nfd > 4 || session.incomingGpuFdCount != texture.nfd ||
        texture.width <= 0 || texture.height <= 0 ||
        texture.width > AT_OVERLAY_FRAME_MAX_WIDTH ||
        texture.height > AT_OVERLAY_FRAME_MAX_HEIGHT) {
        return false;
    }

    for (int &fd : session.gpuFds) {
        if (fd >= 0) close(fd);
        fd = -1;
    }
    session.gpuFramePending = false;
    session.gpuTexture = texture;
    session.gpuTextureGeneration = ++m_nextGpuTextureGeneration;
    for (int i = 0; i < session.incomingGpuFdCount; ++i) {
        session.gpuFds[i] = session.incomingGpuFds[i];
        session.incomingGpuFds[i] = -1;
    }
    session.incomingGpuFdCount = 0;
    session.incomingGpuTexture.clear();
    return true;
}

void OverlayCaptureServer::processGpuFrames()
{
    static bool initialized = false;
    static EGLDisplay display = EGL_NO_DISPLAY;
    static EGLContext context = EGL_NO_CONTEXT;
    static EGLSurface surface = EGL_NO_SURFACE;
    static EGLImageKHR image = EGL_NO_IMAGE_KHR;
    static GLuint texture = 0, framebuffer = 0;
    static GLuint readbackFramebuffer = 0, readbackBuffer = 0;
    static int shmFd = -1;
    static void *mapping = MAP_FAILED;
    static sem_t *captureReady = SEM_FAILED;
    static auto destroyImage = (PFNEGLDESTROYIMAGEKHRPROC)nullptr;
    static bool importFailureLogged = false;
    static uint64_t importedGeneration = 0;
    static bool importerReady = false;
    static uint8_t importerDeviceUuid[16] = {};
    static bool importerDeviceUuidValid = false;

    if (!initialized) {
        initialized = true;
        captureReady = sem_open(AT_OVERLAY_CAPTURE_READY_SEM, O_CREAT, 0600, 0);
        shmFd = shm_open(AT_OVERLAY_FRAME_MAPPING_POSIX, O_CREAT | O_RDWR, 0600);
        if (shmFd >= 0 && ftruncate(shmFd, (off_t)AT_OVERLAY_FRAME_MAPPING_SIZE) == 0)
            mapping = mmap(nullptr, (size_t)AT_OVERLAY_FRAME_MAPPING_SIZE,
                           PROT_READ | PROT_WRITE, MAP_SHARED, shmFd, 0);
    }

    if (captureReady == SEM_FAILED || mapping == MAP_FAILED) {
        requestGpuFallback(m_activeIndex);
        return;
    }

    auto releaseImporter = [&]() {
        if (display == EGL_NO_DISPLAY) return;
        if (image != EGL_NO_IMAGE_KHR && destroyImage)
            destroyImage(display, image);
        image = EGL_NO_IMAGE_KHR;
        if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
            if (framebuffer) glDeleteFramebuffers(1, &framebuffer);
            if (readbackFramebuffer) glDeleteFramebuffers(1, &readbackFramebuffer);
            if (readbackBuffer) glDeleteRenderbuffers(1, &readbackBuffer);
            if (texture) glDeleteTextures(1, &texture);
        }
        framebuffer = texture = readbackFramebuffer = readbackBuffer = 0;
        if (eglGetCurrentContext() != EGL_NO_CONTEXT)
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
        if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
        eglTerminate(display);
        display = EGL_NO_DISPLAY;
        context = EGL_NO_CONTEXT;
        surface = EGL_NO_SURFACE;
        destroyImage = nullptr;
        importerReady = false;
        importerDeviceUuidValid = false;
        importedGeneration = 0;
    };

    auto initImporter = [&](const uint8_t requestedUuid[16], bool uuidValid) {
        if (importerReady && uuidValid && importerDeviceUuidValid &&
            std::memcmp(importerDeviceUuid, requestedUuid, 16) == 0)
            return true;
        if (importerReady && !uuidValid && !importerDeviceUuidValid)
            return true;
        releaseImporter();

        EGLDisplay selectedDisplay = EGL_NO_DISPLAY;
        bool selectedDevice = false;
        if (uuidValid) {
            auto queryDevices = reinterpret_cast<PFNEGLQUERYDEVICESEXTPROC>(
                eglGetProcAddress("eglQueryDevicesEXT"));
            auto queryDeviceBinary = reinterpret_cast<PFNEGLQUERYDEVICEBINARYEXTPROC>(
                eglGetProcAddress("eglQueryDeviceBinaryEXT"));
            auto getPlatformDisplay = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
                eglGetProcAddress("eglGetPlatformDisplayEXT"));
            if (queryDevices && queryDeviceBinary && getPlatformDisplay) {
                EGLint deviceCount = 0;
                if (queryDevices(0, nullptr, &deviceCount) && deviceCount > 0) {
                    std::vector<EGLDeviceEXT> devices((size_t)deviceCount);
                    if (queryDevices(deviceCount, devices.data(), &deviceCount)) {
                        for (EGLint i = 0; i < deviceCount; ++i) {
                            uint8_t deviceUuid[16] = {};
                            EGLint uuidSize = 0;
                            if (queryDeviceBinary(devices[(size_t)i], EGL_DEVICE_UUID_EXT,
                                                  sizeof(deviceUuid), deviceUuid, &uuidSize) &&
                                uuidSize == (EGLint)sizeof(deviceUuid) &&
                                std::memcmp(deviceUuid, requestedUuid, sizeof(deviceUuid)) == 0) {
                                selectedDisplay = getPlatformDisplay(EGL_PLATFORM_DEVICE_EXT,
                                                                      devices[(size_t)i], nullptr);
                                selectedDevice = selectedDisplay != EGL_NO_DISPLAY;
                                break;
                            }
                        }
                    }
                }
            }
        }
        if (selectedDisplay == EGL_NO_DISPLAY) {
            selectedDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        }
        if (uuidValid) {
            Log(Logger::Level::Info, selectedDevice
                ? QStringLiteral("[Overlay] Selected EGL device matching the Vulkan UUID")
                : QStringLiteral("[Overlay] No EGL device matched Vulkan UUID; trying default EGL display"));
        }

        EGLint major = 0, minor = 0;
        if (selectedDisplay == EGL_NO_DISPLAY || !eglInitialize(selectedDisplay, &major, &minor))
            return false;
        display = selectedDisplay;
        destroyImage = reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR"));
        const EGLint configAttrs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE};
        EGLConfig config{};
        EGLint count = 0;
        if (!eglChooseConfig(display, configAttrs, &config, 1, &count) || count == 0 ||
            !eglBindAPI(EGL_OPENGL_API)) {
            releaseImporter();
            return false;
        }
        const EGLint pbufferAttrs[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
        surface = eglCreatePbufferSurface(display, config, pbufferAttrs);
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, nullptr);
        if (context == EGL_NO_CONTEXT || surface == EGL_NO_SURFACE ||
            !eglMakeCurrent(display, surface, surface, context)) {
            releaseImporter();
            return false;
        }
        const char *extensions = reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS));
        auto getUuid = reinterpret_cast<PFNGLGETUNSIGNEDBYTEI_VEXTPROC>(eglGetProcAddress("glGetUnsignedBytei_vEXT"));
        m_gpuDeviceUuidValid = false;
        std::memset(m_gpuDeviceUuid, 0, sizeof(m_gpuDeviceUuid));
        if (extensions && std::strstr(extensions, "GL_EXT_memory_object") && getUuid) {
            getUuid(GL_DEVICE_UUID_EXT, 0, m_gpuDeviceUuid);
            m_gpuDeviceUuidValid = glGetError() == GL_NO_ERROR;
            if (m_gpuDeviceUuidValid) {
                const QByteArray uuid(reinterpret_cast<const char *>(m_gpuDeviceUuid), 16);
                Log(Logger::Level::Info, QString("[Overlay] EGL importer GPU UUID: %1 (%2)")
                    .arg(QString::fromLatin1(uuid.toHex()))
                    .arg(selectedDevice ? QStringLiteral("matched Vulkan device")
                                        : QStringLiteral("default display fallback")));
                if (m_activeIndex >= 0)
                    sendControl(m_activeIndex, m_active, m_allowFrameCapture);
            }
        }
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glGenFramebuffers(1, &framebuffer);
        glGenFramebuffers(1, &readbackFramebuffer);
        glGenRenderbuffers(1, &readbackBuffer);
        if (!texture || !framebuffer || !readbackFramebuffer || !readbackBuffer || !destroyImage ||
            !eglGetProcAddress("eglCreateImageKHR")) {
            releaseImporter();
            return false;
        }
        if (uuidValid) {
            std::memcpy(importerDeviceUuid, requestedUuid, 16);
            importerDeviceUuidValid = true;
        }
        importerReady = true;
        return true;
    };

    if (m_activeIndex < 0) return;
    ClientSession &session = m_sessions[m_activeIndex];
    if (!session.gpuFramePending) return;
    session.gpuFramePending = false;
    if (session.gpuFallbackRequested) return;

    const auto &td = session.gpuTexture;
    if (td.nfd == 0) return;
    const bool frameUuidValid = std::any_of(std::begin(td.device_uuid), std::end(td.device_uuid), [](uint8_t byte) { return byte != 0; });
    if (!initImporter(td.device_uuid, frameUuidValid)) {
        requestGpuFallback(m_activeIndex);
        Log(Logger::Level::Warning, QStringLiteral("[Overlay] Could not initialize EGL importer for Vulkan GPU"));
        return;
    }
    const bool packed32 = td.format == 0x34325241 /* AR24 */ ||
                          td.format == 0x34325258 /* XR24 */ ||
                          td.format == 0x34324241 /* AB24 */ ||
                          td.format == 0x34324258 /* XB24 */ ||
                          td.format == 0x30335241 /* AR30 */ ||
                          td.format == 0x30335258 /* XR30 */ ||
                          td.format == 0x30334241 /* AB30 */ ||
                          td.format == 0x30334258 /* XB30 */;
    bool validPlanes = td.nfd >= 1 && td.nfd <= 4;
    for (int i = 0; validPlanes && i < td.nfd; ++i)
        validPlanes = session.gpuFds[i] >= 0 && td.strides[i] > 0;
    if (td.width <= 0 || td.height <= 0 || !validPlanes || !packed32) {
        requestGpuFallback(m_activeIndex);
        if (!importFailureLogged) {
            Log(Logger::Level::Warning, QString("[Overlay] Unsupported GPU frame: format 0x%1, %2 plane(s)")
                    .arg((uint32_t)td.format, 8, 16, QLatin1Char('0')).arg(td.nfd));
            importFailureLogged = true;
        }
        return;
    }

    if (!eglMakeCurrent(display, surface, surface, context)) {
        requestGpuFallback(m_activeIndex);
        if (!importFailureLogged) {
            Log(Logger::Level::Warning, QString("[Overlay] Cannot activate EGL importer context: 0x%1")
                    .arg(eglGetError(), 0, 16));
            importFailureLogged = true;
        }
        return;
    }
    if (importedGeneration != session.gpuTextureGeneration) {
        if (image != EGL_NO_IMAGE_KHR && destroyImage) {
            destroyImage(display, image);
            image = EGL_NO_IMAGE_KHR;
        }
        std::vector<EGLint> attrs = {
            EGL_WIDTH, td.width, EGL_HEIGHT, td.height,
            EGL_LINUX_DRM_FOURCC_EXT, td.format};
        const EGLint planeFdAttrs[] = {
            EGL_DMA_BUF_PLANE0_FD_EXT, EGL_DMA_BUF_PLANE1_FD_EXT,
            EGL_DMA_BUF_PLANE2_FD_EXT, EGL_DMA_BUF_PLANE3_FD_EXT};
        const EGLint planeOffsetAttrs[] = {
            EGL_DMA_BUF_PLANE0_OFFSET_EXT, EGL_DMA_BUF_PLANE1_OFFSET_EXT,
            EGL_DMA_BUF_PLANE2_OFFSET_EXT, EGL_DMA_BUF_PLANE3_OFFSET_EXT};
        const EGLint planePitchAttrs[] = {
            EGL_DMA_BUF_PLANE0_PITCH_EXT, EGL_DMA_BUF_PLANE1_PITCH_EXT,
            EGL_DMA_BUF_PLANE2_PITCH_EXT, EGL_DMA_BUF_PLANE3_PITCH_EXT};
        const EGLint planeModifierLoAttrs[] = {
            EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT,
            EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_LO_EXT};
        const EGLint planeModifierHiAttrs[] = {
            EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT,
            EGL_DMA_BUF_PLANE2_MODIFIER_HI_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_HI_EXT};
        for (int i = 0; i < td.nfd; ++i) {
            attrs.insert(attrs.end(), {planeFdAttrs[i], session.gpuFds[i],
                planeOffsetAttrs[i], td.offsets[i],
                planePitchAttrs[i], td.strides[i]});
            if (td.modifier != 0x00ffffffffffffffULL) {
                attrs.insert(attrs.end(), {planeModifierLoAttrs[i],
                    (EGLint)(td.modifier & 0xffffffffu),
                    planeModifierHiAttrs[i], (EGLint)(td.modifier >> 32)});
            }
        }
        attrs.push_back(EGL_NONE);
        auto createImage = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
        image = createImage(display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, attrs.data());
        if (image == EGL_NO_IMAGE_KHR) {
            const EGLint importError = eglGetError();
            requestGpuFallback(m_activeIndex);
            if (!importFailureLogged) {
                Log(Logger::Level::Warning, QString("[Overlay] EGL DMA-BUF import failed: 0x%1, format 0x%2, modifier 0x%3")
                        .arg(importError, 0, 16)
                        .arg((uint32_t)td.format, 8, 16, QLatin1Char('0'))
                        .arg(td.modifier, 16, 16, QLatin1Char('0')));
                importFailureLogged = true;
            }
            return;
        }

        auto imageTarget = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
        if (!imageTarget) {
            requestGpuFallback(m_activeIndex);
            return;
        }
        glBindTexture(GL_TEXTURE_2D, texture);
        imageTarget(GL_TEXTURE_2D, image);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        const GLenum framebufferStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (framebufferStatus != GL_FRAMEBUFFER_COMPLETE) {
            requestGpuFallback(m_activeIndex);
            if (!importFailureLogged) {
                Log(Logger::Level::Warning, QString("[Overlay] Imported DMA-BUF framebuffer is incomplete: 0x%1")
                        .arg(framebufferStatus, 0, 16));
                importFailureLogged = true;
            }
            return;
        }
        glBindRenderbuffer(GL_RENDERBUFFER, readbackBuffer);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, td.width, td.height);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, readbackFramebuffer);
        glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                  GL_RENDERBUFFER, readbackBuffer);
        if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            Log(Logger::Level::Warning, QStringLiteral("[Overlay] GPU readback framebuffer is incomplete"));
            requestGpuFallback(m_activeIndex);
            return;
        }
        importedGeneration = session.gpuTextureGeneration;
    }

    auto *hdr = (at_overlay_frame_header *)mapping;
    uint8_t *dst = (uint8_t *)mapping + AT_OVERLAY_FRAME_HEADER_SIZE;
    auto *sequence = reinterpret_cast<uint32_t *>(
        static_cast<uint8_t *>(mapping) + offsetof(at_overlay_frame_header, reserved));
    uint32_t seq = __atomic_load_n(sequence, __ATOMIC_RELAXED);
    if (seq & 1u) ++seq;
    __atomic_store_n(sequence, seq + 1u, __ATOMIC_SEQ_CST);

    const int stride = td.width * 4;
    (void)glGetError();
    glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, readbackFramebuffer);
    glBlitFramebuffer(0, 0, td.width, td.height, 0, 0, td.width, td.height,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, readbackFramebuffer);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, td.width, td.height, GL_BGRA, GL_UNSIGNED_BYTE, dst);
    const GLenum readError = glGetError();
    if (readError != GL_NO_ERROR) {
        __atomic_store_n(sequence, seq + 2u, __ATOMIC_RELEASE);
        requestGpuFallback(m_activeIndex);
        Log(Logger::Level::Warning, QString("[Overlay] GPU frame readback failed: 0x%1")
            .arg(readError, 0, 16));
        return;
    }
    if (td.flip) {
        for (int y = 0; y < td.height / 2; ++y)
            for (int x = 0; x < stride; ++x)
                std::swap(dst[(size_t)y * stride + x], dst[(size_t)(td.height - 1 - y) * stride + x]);
    }
    hdr->width = td.width;
    hdr->height = td.height;
    hdr->stride = stride;
    hdr->format = AT_OVERLAY_FRAME_FORMAT_BGRA8;
    hdr->reserved[1] = td.color_space;
    ++hdr->frame_counter;
    __atomic_store_n(sequence, seq + 2u, __ATOMIC_RELEASE);
    glFinish();
    sem_post(captureReady);
    importFailureLogged = false;
}

void OverlayCaptureServer::start()
{
    if (m_running.exchange(true)) return;

    Log(Logger::Level::Info, QString("[Overlay] Capture server listening on abstract socket %1").arg(AT_OVERLAY_CAPTURE_SOCKET));

    int listenFd = -1;
    while (m_running && listenFd < 0) {
        listenFd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (listenFd < 0) {
            Log(Logger::Level::Warning, QString("[Overlay] socket() failed: %1").arg(strerror(errno)));
        } else if (!bindAbstractSocket(listenFd) || listen(listenFd, 8) != 0) {
            Log(Logger::Level::Warning, QString("[Overlay] bind/listen failed: %1").arg(strerror(errno)));
            close(listenFd);
            listenFd = -1;
        }
        if (listenFd < 0) {
            struct timespec ts{0, 500000000L};
            nanosleep(&ts, nullptr);
        }
    }

    while (m_running && listenFd >= 0) {
        std::vector<struct pollfd> pfds;
        pfds.reserve(m_sessions.size() + 2);
        pfds.push_back({listenFd, POLLIN, 0});
        for (const ClientSession &s : m_sessions) pfds.push_back({(int)s.conn, POLLIN, 0});

        if (m_wakeFd >= 0)
            pfds.push_back({m_wakeFd, POLLIN, 0});

        if (poll(pfds.data(), pfds.size(), 30) < 0)
            continue;
        if (!m_running)
            break;
        if (m_wakeFd >= 0 && (pfds.back().revents & POLLIN)) {
            eventfd_t pending;
            while (eventfd_read(m_wakeFd, &pending) < 0 && errno == EINTR) {}
        }

        if ((pfds[0].revents & POLLIN) && acceptClient(listenFd)) continue;

        applySwitchRequest();

        for (int i = (int)m_sessions.size() - 1; i >= 0; --i) {
            const short revents = pfds[i + 1].revents;
            flush(m_sessions[i]);
            bool dead = m_sessions[i].dead || (revents & (POLLHUP | POLLERR)) != 0;
            if (!dead && (revents & POLLIN)) {
                dead = !receiveClientData(m_sessions[i]);
            }
            if (dead) removeSession(i);
        }

        pushDirtyState();
        processGpuFrames();
    }

    closeAllSessions();
    if (listenFd >= 0) close(listenFd);
    Log(Logger::Level::Info, "[Overlay] Capture server stopped");
}

#else

void OverlayCaptureServer::start() {}

#endif
