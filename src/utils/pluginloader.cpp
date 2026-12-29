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

#include "pluginloader.h"
#include "metadatareader.h"
#include "logger.h"
#include "config.h"
#include "src/data.h"

#include <QPluginLoader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QDir>
#include <QSaveFile>
#include <QCoreApplication>
#include <QSet>
#include <utility>

namespace {

QStringList pluginFiles(const QDir &folder, const QString &relative, bool installing = false)
{
    const auto filters = QDir::Files | QDir::NoSymLinks;
    if (relative == "bin") {
        auto files = folder.entryList(installing ? filters : filters | QDir::Executable);
        files.removeAll("metadata.json");
        return files;
    }
    return folder.entryList({"*.dll", "*.so"}, filters);
}

bool copyFile(const QString &source, const QString &destination)
{
    QFile input(source);
    QSaveFile output(destination);
    if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly)) return false;
    while (!input.atEnd()) {
        const QByteArray chunk = input.read(65536);
        if (chunk.isEmpty() || output.write(chunk) != chunk.size()) return false;
    }
    return input.error() == QFile::NoError && output.commit();
}

}

PluginManager::PluginManager(QObject *parent) : QObject(parent)
{
    QJsonObject general = Config::getValue("general").toJsonObject();
    m_currentLanguage = general["language"].toString();
    if (m_currentLanguage.isEmpty()) {
        m_currentLanguage = QLocale::system().name();
    }
}

PluginManager::~PluginManager()
{
    unloadPlugins();
}

QList<PluginManager::PluginInfo> PluginManager::scanPlugins()
{
    m_registry.clear();
    Log(Logger::Level::Info, QStringLiteral("[plugin-loader] Scanning for plugins"));

    auto processFile = [&](const QString &path, PluginInfo info) {
        if (info.name.isEmpty()) {
            Log(Logger::Level::Warning,
                QStringLiteral("[plugin-loader] Metadata missing or invalid: %1").arg(path));
            return;
        }

        const QString arch = getFileArch(path);
        if (arch.isEmpty()) {
            Log(Logger::Level::Warning,
                QStringLiteral("[plugin-loader] Skipping '%1' v%2: invalid architecture: %3")
                .arg(info.name, info.version, path));
            return;
        }

        if (info.minAppVersion.isEmpty()) {
            Log(Logger::Level::Warning,
                QStringLiteral("[plugin-loader] Skipping '%1' v%2 (%3): minAppVersion not specified")
                .arg(info.name, info.version, arch));
            return;
        }

        if (isVersionLess(APP_VERSION, info.minAppVersion)) {
            Log(Logger::Level::Warning,
                QStringLiteral("[plugin-loader] Skipping '%1' v%2 (%3): requires app version >= %4, current: %5")
                .arg(info.name, info.version, arch, info.minAppVersion, APP_VERSION));
            return;
        }

        for (int i = 0; i < m_registry.size(); ++i) {
            if (m_registry[i].name == info.name) {
                if (m_registry[i].type != info.type) return;
                m_registry[i].archPaths[arch] = path;
                Log(Logger::Level::Info,
                    QStringLiteral("[plugin-loader] Added %1 path for: %2").arg(arch, info.name));
                return;
            }
        }

        info.archPaths[arch] = path;
        m_registry << info;
        Log(Logger::Level::Info,
            QStringLiteral("[plugin-loader] Registered: %1 (%2)").arg(info.name, arch));
    };

    QDir pluginDir(Config::getConfigDirPath() + "plugins/");
    if (!pluginDir.exists())
        pluginDir.mkpath(".");

    QMap<QString, QJsonObject> external;
    for (const auto &relative : MetaDataReader::pluginFolders(pluginDir)) {
        const QDir folder(pluginDir.filePath(relative));
        const auto entries = MetaDataReader::externalMetadata(folder);
        for (auto it = entries.cbegin(); it != entries.cend(); ++it)
            external.insert(folder.absoluteFilePath(it.key()), it.value());

        for (const auto &file : pluginFiles(folder, relative)) {
            if (entries.contains(file)) continue;
            const QString path = QDir::toNativeSeparators(folder.absoluteFilePath(file));
            processFile(path, readPluginMeta(path));
        }
    }

    QSet<QString> embeddedNames;
    for (const auto &plugin : std::as_const(m_registry))
        embeddedNames.insert(plugin.name);

    for (auto it = external.cbegin(); it != external.cend(); ++it) {
        PluginInfo info;
        parseCommonMeta(it.value(), info);
        if (!embeddedNames.contains(info.name))
            processFile(QDir::toNativeSeparators(it.key()), info);
    }

    Log(Logger::Level::Info,
        QStringLiteral("[plugin-loader] Scan complete: %1 plugin(s) registered").arg(m_registry.size()));

    return m_registry;
}

void PluginManager::loadPlugins(const QMap<QString, QStringList> &errors)
{
    for (const auto& info : std::as_const(m_registry)) {
        if (errors.contains(info.name)) continue;
        if (info.targetTitle == "main-program" || info.provider == info.name) {
            loadPlugin(info.name);
        }
    }
}

void PluginManager::unloadPlugins()
{
    QList<QString> plugins = m_loaded.keys();
    for (int i = plugins.size() - 1; i >= 0; --i) {
        unloadPlugin(plugins[i]);
    }
    m_registry.clear();
}

QStringList PluginManager::loadedPlugins() const
{
    return m_loaded.keys();
}

QObject* PluginManager::getPlugin(const QString &name)
{
    if (!m_loaded.contains(name)) return nullptr;
    return m_loaded[name]->instance();
}

bool PluginManager::isVersionLess(const QString &a, const QString &b)
{
    const QString cleanA = a.section(' ', 0, 0);
    const QString cleanB = b.section(' ', 0, 0);

    const QStringList aParts = cleanA.split('.');
    const QStringList bParts = cleanB.split('.');
    const int count = qMax(aParts.size(), bParts.size());

    for (int i = 0; i < count; ++i) {
        const int aVal = i < aParts.size() ? aParts[i].toInt() : 0;
        const int bVal = i < bParts.size() ? bParts[i].toInt() : 0;
        if (aVal != bVal)
            return aVal < bVal;
    }
    return false;
}

bool PluginManager::loadPlugin(const QString &name)
{
    const auto registry = m_registry;
    for (const auto& info : registry) {
        if (info.name != name) continue;
#if defined(Q_PROCESSOR_X86_64)
        const QString arch = QStringLiteral("x64");
#else
        const QString arch = QStringLiteral("x86");
#endif
        const QString path = info.archPaths.value(arch);
        QPluginLoader* loader = new QPluginLoader(path, this);
        QObject* plugin = loader->instance();
        if (plugin) {
            m_loaded[name] = loader;
            qobject_cast<PluginInterface*>(plugin)->setLanguage(m_currentLanguage);
            return true;
        }
        delete loader;
    }
    return false;
}

bool PluginManager::unloadPlugin(const QString &name)
{
    if (!m_loaded.contains(name)) return false;

    QPluginLoader *loader = m_loaded[name];
    loader->unload();
    delete loader;
    m_loaded.remove(name);
    return true;
}

void PluginManager::parseCommonMeta(const QJsonObject &obj, PluginInfo &info)
{
    info.name           = obj["name"].toString();
    info.version        = obj["version"].toString();
    info.minAppVersion  = obj["minAppVersion"].toString();
    info.description    = obj["description"].toString();
    info.type           = obj["type"].toString();
    info.category       = obj["category"].toString();

    const QJsonArray arr = obj["dependencies"].toArray();
    for (const QJsonValue& val : arr) {
        info.dependencies << val.toString();
    }

    QJsonObject target = obj["target"].toObject();
    info.provider = obj["provider"].toString();
    info.targetTitle      = target["title"].toString();
    const auto executable = target["executable"];
    if (executable.isArray()) {
        for (const auto &entry : executable.toArray()) {
            const QString name = entry.toString().trimmed();
            if (!name.isEmpty() && !info.targetExecutables.contains(name))
                info.targetExecutables.append(name);
        }
    } else if (!executable.toString().isEmpty()) {
        info.targetExecutables.append(executable.toString());
    }

    info.textMode = obj["textMode"].toString(QStringLiteral("whole"));
    info.settings = obj["settings"].toArray();
}

PluginManager::PluginInfo PluginManager::readPluginMeta(const QString &path)
{
    MetaDataReader loader(path);
    PluginInfo info;
    parseCommonMeta(loader.metaData(), info);
    return info;
}

QString PluginManager::getFileArch(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QString();

    QByteArray header = f.read(64);
    f.close();

    // ELF (Linux)
    if (header.size() >= 5 && header.startsWith("\x7F""ELF")) {
        return header[4] == 1 ? QStringLiteral("x86") : QStringLiteral("x64");
    }

    // PE (Windows)
    if (header.size() >= 0x40 && header.startsWith("MZ")) {
        uint32_t peOffset = *reinterpret_cast<const uint32_t*>(header.constData() + 0x3C);
        QFile f2(path);
        if (!f2.open(QIODevice::ReadOnly)) return QString();
        if (!f2.seek(peOffset + 4)) return QString();
        QByteArray machine = f2.read(2);
        f2.close();
        if (machine.size() < 2) return QString();
        uint16_t m = *reinterpret_cast<const uint16_t*>(machine.constData());
        if (m == 0x014C) return QStringLiteral("x86");
        if (m == 0x8664) return QStringLiteral("x64");
    }

    return QString();
}

void PluginManager::syncSeedPlugins()
{
    const QString folder = QStringLiteral("at-plugins-install");
    QString seed = QDir::current().filePath(folder);
    if (!QDir(seed).exists())
        seed = QDir(QCoreApplication::applicationDirPath()).filePath(folder);

    if (!QDir(seed).exists()) return;

    const QString destDir = Config::getConfigDirPath() + QStringLiteral("plugins/");

    if (!QDir().mkpath(destDir)) {
        return;
    }

    syncSeedDir(seed, destDir);
}

void PluginManager::syncSeedDir(const QString &seedDir, const QString &destDir)
{
    auto syncExternal = [](const QDir &source, const QDir &dest, const auto &components) {
        if (components.isEmpty()) return;
        const QFileInfo manifest(dest.filePath("metadata.json"));
        if (manifest.isSymLink()) return;
        auto installed = MetaDataReader::externalMetadata(dest);
        if (manifest.exists() && installed.isEmpty()) return;

        bool changed = false;
        for (auto it = components.cbegin(); it != components.cend(); ++it) {
            const auto &meta = it.value();
            const QString version = meta["version"].toString();
            const QString current = installed.value(it.key())["version"].toString();
            if (isVersionLess(APP_VERSION, meta["minAppVersion"].toString()) || isVersionLess(version, current))
                continue;

            const QString src = source.filePath(it.key());
            const QString dst = dest.filePath(it.key());
            const QString arch = getFileArch(src);
            if (arch.isEmpty() || QFileInfo(dst).isSymLink()) continue;
            if (current != version || getFileArch(dst) != arch) {
                if (!installed.contains(it.key()) && MetaDataReader::hasEmbeddedMetadata(dst)) continue;
                if (!copyFile(src, dst)) {
                    Log(Logger::Level::Warning, QString("[plugin-loader] Failed to install %1").arg(dst));
                    continue;
                }
            }
            if (installed.value(it.key()) != meta) {
                installed.insert(it.key(), meta);
                changed = true;
            }
        }

        if (!changed) return;
        QJsonArray entries;
        for (const auto &meta : std::as_const(installed))
            entries.append(meta);

        const auto data = QJsonDocument(entries).toJson();
        QSaveFile output(manifest.filePath());
        if (!output.open(QIODevice::WriteOnly) || output.write(data) != data.size() || !output.commit())
            Log(Logger::Level::Warning, QString("[plugin-loader] Failed to save %1").arg(manifest.filePath()));
    };

    const QDir seed(seedDir);
    const QDir root(destDir);
    if (QFileInfo(root.absolutePath()).isSymLink()) return;
    for (const auto &relative : MetaDataReader::pluginFolders(seed)) {
        QDir dest = root;
        bool safe = true;
        for (const auto &part : relative.split('/')) {
            dest.setPath(dest.filePath(part));
            if (QFileInfo(dest.path()).isSymLink()) {
                safe = false;
                break;
            }
        }
        if (!safe || !dest.mkpath(".")) continue;

        const QDir source(seed.filePath(relative));
        const auto external = MetaDataReader::externalMetadata(source);
        for (const auto &file : pluginFiles(source, relative, true)) {
            if (!external.contains(file))
                syncPluginFile(source.absoluteFilePath(file), dest.absoluteFilePath(file));
        }

        syncExternal(source, dest, external);
    }
}

void PluginManager::syncPluginFile(const QString &srcPath, const QString &dstPath)
{
    if (QFileInfo::exists(dstPath)) {
        const PluginInfo srcInfo = readPluginMeta(srcPath);
        const PluginInfo dstInfo = readPluginMeta(dstPath);
        if (srcInfo.version.isEmpty() || dstInfo.version.isEmpty()) return;
        if (!isVersionLess(dstInfo.version, srcInfo.version)) return;
    }

    if (!copyFile(srcPath, dstPath)) {
        Log(Logger::Level::Warning, QStringLiteral("[plugin-loader] Failed to copy seed plugin: %1").arg(srcPath));
        return;
    }
#ifdef Q_OS_LINUX
    QFile::setPermissions(dstPath, QFile::permissions(srcPath));
#endif
    Log(Logger::Level::Info, QStringLiteral("[plugin-loader] Updated from seed: %1").arg(QFileInfo(dstPath).fileName()));
}

QMap<QString, QStringList> PluginManager::resolveDependencies(QList<PluginInfo>& plugins)
{
    QMap<QString, QStringList> errorsMap;

    QMap<QString, const PluginInfo *> available;
    for (const auto& p : plugins) {
        available.insert(p.name, &p);
    }

    for (auto &plugin : plugins) {
        plugin.runtimeDirs = {};
        QStringList missingDeps;
        QStringList runtimeDeps;
        QMap<QString, QString> commonPaths;

        for (const QString& depName : plugin.dependencies) {
            const auto *dep = available.value(depName);
            if (!dep) {
                missingDeps << depName;
                continue;
            }
            if (dep->type != "runtime") continue;

            QMap<QString, QString> paths;
            for (auto it = dep->archPaths.cbegin(); it != dep->archPaths.cend(); ++it) {
                const QString folder = QFileInfo(it.value()).absolutePath();
                if (runtimeDeps.isEmpty() || commonPaths.value(it.key()) == folder)
                    paths.insert(it.key(), folder);
            }
            commonPaths = paths;
            runtimeDeps << depName;
        }
        for (auto it = commonPaths.cbegin(); it != commonPaths.cend(); ++it)
            plugin.runtimeDirs.insert(it.key(), it.value());
        
        if (!runtimeDeps.isEmpty() && commonPaths.isEmpty())
            missingDeps.append(runtimeDeps);

        if (!missingDeps.isEmpty()) {
            errorsMap[plugin.name] = missingDeps;
        }
    }

    return errorsMap;
}
