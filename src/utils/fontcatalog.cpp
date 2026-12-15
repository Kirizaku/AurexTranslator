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

#include "fontcatalog.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRawFont>
#include <QSet>
#include <QStandardPaths>
#include <QThread>

FontCatalog::FontCatalog(QObject *parent)
    : QObject(parent) {}

FontCatalog::~FontCatalog()
{
    if (m_worker) {
        m_worker->requestInterruption();
        m_worker->wait();
    }
}

// ===============================================================
// Background font discovery
// ===============================================================

void FontCatalog::start()
{
    if (m_started)
        return;

    m_started = true;

    QStringList dirs = QStandardPaths::standardLocations(QStandardPaths::FontsLocation);
#ifdef Q_OS_LINUX
    dirs << QStringLiteral("/usr/share/fonts") << QStringLiteral("/usr/local/share/fonts")
         << QDir::homePath() + QStringLiteral("/.fonts");
#endif
    dirs.removeDuplicates();

    m_worker = QThread::create([this, dirs] {
        QList<Entry> entries;
        QSet<QString> seen; // by name: a family often sits in more than one folder

        for (const QString &dir : dirs) {
            QDirIterator it(dir, {QStringLiteral("*.ttf"), QStringLiteral("*.otf"), QStringLiteral("*.ttc")},
                            QDir::Files, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);

            while (it.hasNext()) {
                if (QThread::currentThread()->isInterruptionRequested())
                    return;

                const QString path = it.next();
                const QRawFont font(path, 16.0);
                if (!font.isValid())
                    continue;

                QString name = font.familyName();
                const QString style = font.styleName();
                if (!style.isEmpty() && style != QLatin1String("Regular"))
                    name += QLatin1Char(' ') + style;

                const QString key = name.toLower();
                if (name.isEmpty() || seen.contains(key))
                    continue;

                seen.insert(key);
                entries.append({name, path});
            }
        }

        std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
            return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
        });
        QMetaObject::invokeMethod(this, [this, entries] { finish(entries); }, Qt::QueuedConnection);
    });
    m_worker->setParent(this);
    m_worker->start();
}

// ===============================================================
// Catalog lookup
// ===============================================================

QString FontCatalog::pathAt(int index) const
{
    return index >= 0 && index < m_paths.size() ? m_paths.at(index) : QString();
}

int FontCatalog::indexOfPath(const QString &path) const
{
    if (path.isEmpty())
        return m_ready ? 0 : -1;

    const QString wanted = QDir::fromNativeSeparators(QFileInfo(path).absoluteFilePath());
    for (int i = 1; i < m_paths.size(); ++i) {
        if (QDir::fromNativeSeparators(QFileInfo(m_paths.at(i)).absoluteFilePath()).compare(wanted, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

void FontCatalog::finish(const QList<Entry> &entries)
{
    m_names = {tr("(default)")};
    m_paths = {QString()};
    for (const Entry &e : entries) {
        m_names << e.name;
        m_paths << e.path;
    }
    m_ready = true;
    emit ready();
}
