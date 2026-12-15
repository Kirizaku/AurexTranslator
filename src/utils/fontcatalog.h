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

#ifndef FONTCATALOG_H
#define FONTCATALOG_H

#include <QObject>
#include <QString>
#include <QStringList>

class QThread;

// The font files installed on the system, with the names they go by (not the file names), for
// choosing the font of the overlay in the game. Looking at every font file takes a while, so it is
// done once, in the background
class FontCatalog : public QObject
{
    Q_OBJECT
public:
    explicit FontCatalog(QObject *parent = nullptr);
    ~FontCatalog() override;

    void start();
    bool isReady() const { return m_ready; }

    QStringList names() const { return m_names; } // The first one is the default font (no file), the rest are sorted by name
    QString pathAt(int index) const;
    int indexOfPath(const QString &path) const; // The index of the font file, -1 when it is not one of them (the empty path is the default one)

signals:
    void ready();

private:
    struct Entry {
        QString name;
        QString path;
    };

    void finish(const QList<Entry> &entries);

    bool m_started = false;
    QThread *m_worker = nullptr;
    bool m_ready = false;
    QStringList m_names;
    QStringList m_paths;
};

#endif // FONTCATALOG_H
