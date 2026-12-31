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

#include "overlayhookbridge.h"
#include "overlaycontroller.h"

#include "src/UI/hook/hooktextmodel.h"
#include "src/utils/overlay_protocol.h"

#include <QTimer>

namespace {

constexpr int kRebuildMs = 150; // the previews change all the time: the game gets them at this rate
constexpr int kMaxBlocks = 200; // more than that cannot be told apart in a list anyway
constexpr int kPreviewChars = 160;

// the field and record separators must not be in the text
QString oneLine(QString text)
{
    text.replace(QLatin1Char('\n'), QLatin1Char(' '));
    text.replace(QLatin1Char('\r'), QLatin1Char(' '));
    text.replace(QChar(AT_OVERLAY_HISTORY_SEPARATOR), QLatin1Char(' '));
    text.replace(QChar(AT_OVERLAY_HOOK_FIELD_SEPARATOR), QLatin1Char(' '));
    text.replace(QChar(AT_OVERLAY_HOOK_SECTION_SEPARATOR), QLatin1Char(' '));

    if (text.size() > kPreviewChars) {
        text = text.left(kPreviewChars) + QStringLiteral("...");
    }
    return text;
}

QString labelOf(const HookTextModel *model, const QString &source)
{
    if (model->isGroup(source))
        return QObject::tr("Group (%1)").arg(model->groupMembers(source).size());

    QString label = HookTextModel::displayLabel(source);
    const int variant = HookTextModel::variantOf(source);
    if (variant > 0) {
        label += QObject::tr("  [variant %1]").arg(variant);
    }
    return label;
}

} // namespace

OverlayHookBridge::OverlayHookBridge(HookTextModel *model, OverlayController *overlay, QObject *parent)
    : QObject(parent)
    , m_model(model)
    , m_overlay(overlay)
    , m_timer(new QTimer(this))
{
    m_overlay->setHookModel(m_model);
    m_timer->setSingleShot(true);
    m_timer->setInterval(kRebuildMs);
    connect(m_timer, &QTimer::timeout, this, &OverlayHookBridge::rebuild);

    connect(m_model, &HookTextModel::changed, this, &OverlayHookBridge::scheduleRebuild);
    connect(m_model, &HookTextModel::previewsChanged, this, &OverlayHookBridge::scheduleRebuild);

    rebuild();
}

bool OverlayHookBridge::handleCommand(int command, float arg0, float arg1, float arg2)
{
    switch (command) {
    case AT_OVERLAY_CMD_HOOK_OPEN:
        m_model->syncDraftToApplied(); // the list starts from what is shown, like the dialog's
        rebuild();
        return true;
    case AT_OVERLAY_CMD_HOOK_TOGGLE: {
        const QString source = blockAt(qRound(arg0), arg1);
        if (!source.isEmpty())
            m_model->setDraftSelected(source, arg2 > 0.5f);
        rebuild();
        return true;
    }
    case AT_OVERLAY_CMD_HOOK_MOVE: {
        const QString source = blockAt(qRound(arg0), arg1);
        const QString neighbour = blockAt(qRound(arg2), arg1);
        if (!source.isEmpty() && !neighbour.isEmpty())
            m_model->moveHookNextTo(source, neighbour);
        rebuild();
        return true;
    }
    case AT_OVERLAY_CMD_HOOK_PICK: {
        const QString source = blockAt(qRound(arg0), arg1);
        if (!source.isEmpty()) {
            if (arg2 > 0.5f) m_picked.insert(source); else m_picked.remove(source);
            rebuild();
        }
        return true;
    }
    case AT_OVERLAY_CMD_HOOK_GROUP: {
        // in the order they are listed in, as the dialog's Group button does
        QStringList picked;
        for (const QString &source : m_order) {
            if (m_picked.contains(source))
                picked << source;
        }
        if (picked.size() < 2) {
            emit infoMessage(tr("[Overlay] Pick at least two blocks or groups to combine them."));
            return true;
        }
        m_picked.clear();
        m_model->groupSources(picked);
        rebuild();
        return true;
    }
    case AT_OVERLAY_CMD_HOOK_UNGROUP: {
        const QString source = blockAt(qRound(arg0), arg1);
        if (!source.isEmpty() && m_model->isGroup(source))
            m_model->ungroup(source);
        rebuild();
        return true;
    }
    case AT_OVERLAY_CMD_HOOK_DELETE_SAVED: {
        if (quint32(qRound(arg1)) != m_orderVersion)
            return true;

        const int place = qRound(arg0);
        if (place >= 0 && place < m_savedSources.size()) {
            m_model->deleteSaved(m_savedSources.at(place));
        }
        else if (place >= m_savedSources.size() && place - m_savedSources.size() < m_savedGroups.size()) {
            m_model->deleteSavedGroup(m_savedGroups.at(place - m_savedSources.size()));
        }
        rebuild();
        return true;
    }
    case AT_OVERLAY_CMD_HOOK_ADD_PLUGIN: {
        const QString source = blockAt(qRound(arg0), arg1);
        if (source.isEmpty())
            return true;

        // as the menu of a card in the dialog: the picked ones when this one is among them
        QStringList targets;
        if (m_picked.contains(source)) {
            for (const QString &candidate : m_order) {
                if (m_picked.contains(candidate))
                    targets << (m_model->isGroup(candidate) ? m_model->groupMembers(candidate) : QStringList{candidate});
            }
        } else {
            targets << (m_model->isGroup(source) ? m_model->groupMembers(source) : QStringList{source});
        }
        emit pluginHooksRequested(targets);
        return true;
    }
    case AT_OVERLAY_CMD_HOOK_SAVE_ONE: {
        const QString source = blockAt(qRound(arg0), arg1);
        if (!source.isEmpty()) {
            m_model->setDraftSelected(source, true);
            save();
            rebuild();
        }
        return true;
    }
    case AT_OVERLAY_CMD_HOOK_APPLY:
        m_model->applySelection();
        rebuild();
        return true;
    case AT_OVERLAY_CMD_HOOK_SAVE:
        save();
        rebuild();
        return true;
    case AT_OVERLAY_CMD_HOOK_CLEAR:
        m_model->requestClear();
        rebuild();
        return true;
    case AT_OVERLAY_CMD_HOOK_SET_MODE:
        m_model->setDisplayMode(qRound(arg0) == AT_OVERLAY_HOOK_MODE_SHOW_ALL ? HookTextModel::ShowAllSelected
                                                                              : HookTextModel::FollowLastChanged);
        rebuild();
        return true;
    case AT_OVERLAY_CMD_HOOK_SET_WAIT:
        m_model->setBurstMs(qBound(0, qRound(arg0), 2000));
        rebuild();
        return true;
    default:
        return false;
    }
}

void OverlayHookBridge::scheduleRebuild()
{
    if (!m_timer->isActive())
        m_timer->start();
}

void OverlayHookBridge::rebuild()
{
    m_timer->stop();

    QStringList order = m_model->displayOrder();
    if (order.size() > kMaxBlocks)
        order = order.mid(0, kMaxBlocks);

    const QStringList savedSources = m_model->savedSources();
    const QList<QStringList> savedGroups = m_model->savedGroups();

    // a pick of a block that is gone (or was grouped) is no pick
    for (auto it = m_picked.begin(); it != m_picked.end();) {
        if (!order.contains(*it)) it = m_picked.erase(it); else ++it;
    }

    // the places the commands name change with what is listed, the blocks or the saved ones
    if (order != m_order || savedSources != m_savedSources || savedGroups != m_savedGroups) {
        m_order = order;
        m_savedSources = savedSources;
        m_savedGroups = savedGroups;
        ++m_orderVersion;
    }

    QByteArray records;
    for (const QString &source : m_order) {
        int flags = 0;
        if (m_model->isDraftSelected(source)) flags |= AT_OVERLAY_HOOK_SELECTED;
        if (m_model->isGroup(source)) flags |= AT_OVERLAY_HOOK_GROUP;
        if (m_picked.contains(source)) flags |= AT_OVERLAY_HOOK_PICKED;

        QByteArray record = oneLine(labelOf(m_model, source)).toUtf8();
        record.append(AT_OVERLAY_HOOK_FIELD_SEPARATOR);
        record.append(char('0' + flags));
        record.append(AT_OVERLAY_HOOK_FIELD_SEPARATOR);
        record.append(oneLine(m_model->latestOriginal(source)).toUtf8());

        if (records.size() + record.size() + 1 > CAPTURE_HOOKS_TEXT_MAX / 2) {
            break; // what does not fit is not offered (half is kept for the saved ones)
        }
        if (!records.isEmpty()) {
            records.append(AT_OVERLAY_HISTORY_SEPARATOR);
        }

        records.append(record);
    }

    // the saved ones: after the blocks, behind a mark of their own
    records.append(AT_OVERLAY_HOOK_SECTION_SEPARATOR);
    bool first = true;
    auto addSaved = [&](char kind, const QString &label, const QString &text) -> bool {
        QByteArray record;
        record.append(kind);
        record.append(AT_OVERLAY_HOOK_FIELD_SEPARATOR);
        record.append(oneLine(label).toUtf8());
        record.append(AT_OVERLAY_HOOK_FIELD_SEPARATOR);
        record.append(oneLine(text).toUtf8());

        if (records.size() + record.size() + 1 > CAPTURE_HOOKS_TEXT_MAX) {
            return false;
        }

        if (!first)
            records.append(AT_OVERLAY_HISTORY_SEPARATOR);

        first = false;

        records.append(record);
        return true;
    };
    bool savedFull = false;
    for (const QString &source : m_savedSources) {
        QString label = HookTextModel::displayLabel(source);
        const int variant = HookTextModel::variantOf(source);

        if (variant > 0)
            label += tr("  [variant %1]").arg(variant);

        if (!addSaved('0', label, m_model->latestOriginal(source))) {
            savedFull = true;
            break;
        }
    }
    for (const QStringList &members : m_savedGroups) {
        // Commands use indices in the complete saved list. Only send a prefix;
        // skipping a large record would shift every following command's target
        if (savedFull) break;
        QString combined;
        for (const QString &member : members) {
            combined += m_model->latestOriginal(member);
        }
        if (!addSaved('1', tr("Group (%1)").arg(members.size()), combined))
            break;
    }

    m_overlay->setHooks(m_model->displayMode(), m_model->burstMs(), m_orderVersion, records);
}

// The block of the place the game named, as long as the list is the one it was looking at
QString OverlayHookBridge::blockAt(int place, float orderVersion) const
{
    if (quint32(qRound(orderVersion)) != m_orderVersion)
        return QString();
    return m_order.value(place);
}

void OverlayHookBridge::save()
{
    if (m_model->savableSelected().isEmpty()) {
        emit infoMessage(tr("[Overlay] Select at least one specific block to save - an address, a variant, "
                            "a named source or a group. The plain \"Hook\" stream cannot be saved."));
        return;
    }
    m_model->saveSelection();
    emit infoMessage(tr("[Overlay] The selected hook blocks are saved."));
}
