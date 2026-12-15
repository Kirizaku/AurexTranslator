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

#ifndef OVERLAYHOOKBRIDGE_H
#define OVERLAYHOOKBRIDGE_H

#include <QObject>
#include <QSet>
#include <QStringList>

class HookTextModel;
class OverlayController;
class QTimer;

class OverlayHookBridge : public QObject
{
    Q_OBJECT
public:
    OverlayHookBridge(HookTextModel *model, OverlayController *overlay, QObject *parent = nullptr);

    bool handleCommand(int command, float arg0, float arg1, float arg2);

signals:
    void infoMessage(const QString &message);
    void pluginHooksRequested(const QStringList &sources);

private:
    void scheduleRebuild();
    void rebuild();
    QString blockAt(int place, float orderVersion) const;
    void save();

    HookTextModel *m_model;
    OverlayController *m_overlay;
    QTimer *m_timer;
    QStringList m_order;                // what the game was last told, by place
    QStringList m_savedSources;         // the saved ones the game was told, by place: blocks first,
    QList<QStringList> m_savedGroups;   // then groups
    QSet<QString> m_picked;             // picked for a group
    quint32 m_orderVersion = 1;
};

#endif // OVERLAYHOOKBRIDGE_H
