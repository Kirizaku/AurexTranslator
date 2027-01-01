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

#include "browserdetector.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QStandardPaths>

namespace {

struct Browser {
    QStringList commands;
    QStringList windowsPaths;
};

// The first match is also the default. Keep preview channels after stable browsers
const Browser browsers[] = {
    {{"chromium", "chromium-browser"}, {"Chromium/Application/chrome.exe"}},
    {{"google-chrome", "google-chrome-stable", "chrome"}, {"Google/Chrome/Application/chrome.exe"}},
    {{"microsoft-edge", "microsoft-edge-stable", "msedge"}, {"Microsoft/Edge/Application/msedge.exe"}},
    {{"brave-browser", "brave-browser-stable", "brave"}, {"BraveSoftware/Brave-Browser/Application/brave.exe"}},
    {{"vivaldi", "vivaldi-stable"}, {"Vivaldi/Application/vivaldi.exe"}},
    {{"opera", "opera-stable"}, {"Opera/opera.exe", "Programs/Opera/opera.exe"}},
    {{"opera-gx"}, {"Opera GX/opera.exe", "Programs/Opera GX/opera.exe"}},
    {{"ungoogled-chromium", "ungoogled-chromium-browser"}, {"Ungoogled Chromium/Application/chrome.exe"}},
    {{"google-chrome-beta"}, {"Google/Chrome Beta/Application/chrome.exe"}},
    {{"google-chrome-unstable"}, {"Google/Chrome Dev/Application/chrome.exe"}},
    {{}, {"Google/Chrome SxS/Application/chrome.exe"}},
    {{"microsoft-edge-beta"}, {"Microsoft/Edge Beta/Application/msedge.exe"}},
    {{"microsoft-edge-dev"}, {"Microsoft/Edge Dev/Application/msedge.exe"}},
    {{}, {"Microsoft/Edge SxS/Application/msedge.exe"}},
    {{"brave-browser-beta"}, {"BraveSoftware/Brave-Browser-Beta/Application/brave.exe"}},
    {{"brave-browser-nightly"}, {"BraveSoftware/Brave-Browser-Nightly/Application/brave.exe"}},
    {{"vivaldi-snapshot"}, {"Vivaldi Snapshot/Application/vivaldi.exe"}},
    {{"opera-beta"}, {"Opera beta/opera.exe", "Programs/Opera beta/opera.exe"}},
    {{"opera-developer"}, {"Opera developer/opera.exe", "Programs/Opera developer/opera.exe"}},
};

} // namespace

QStringList BrowserDetector::availableBrowsers()
{
    QStringList result;
    QSet<QString> seen;
    const auto append = [&](const QString &path) {
        if (path.isEmpty()) return;
        const QFileInfo file(path);
        if (!file.isFile() || !file.isExecutable()) return;

        QString key = file.canonicalFilePath();
#ifdef Q_OS_WIN
        key = key.toCaseFolded();
#endif
        if (key.isEmpty() || seen.contains(key)) return;
        seen.insert(key);
        result.append(path);
    };

#ifdef Q_OS_WIN
    QStringList roots;
    for (const char *variable : {"ProgramW6432", "ProgramFiles", "ProgramFiles(x86)", "LOCALAPPDATA"}) {
        const QString root = qEnvironmentVariable(variable);
        if (!root.isEmpty() && !roots.contains(root, Qt::CaseInsensitive))
            roots.append(root);
    }
#endif

    for (const auto &browser : browsers) {
        for (const auto &command : browser.commands)
            append(QStandardPaths::findExecutable(command));
#ifdef Q_OS_WIN
        for (const auto &root : roots) {
            for (const auto &relative : browser.windowsPaths)
                append(QDir(root).filePath(relative));
        }
#endif
    }
    return result;
}
