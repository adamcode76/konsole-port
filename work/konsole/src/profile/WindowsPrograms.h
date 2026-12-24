/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef KONSOLE_WINDOWSPROGRAMS_H
#define KONSOLE_WINDOWSPROGRAMS_H

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QStringList>

#include <utility>

namespace Konsole::WindowsPrograms
{
// A copied portable installation must not retain absolutes pointing into the
// previous installation. Store short commands in profiles and resolve at launch.
inline QString installedFile(const QString &base, const QString &relative)
{
    if (base.isEmpty() || !QDir::isAbsolutePath(base)) {
        return {};
    }
    const QFileInfo file(QDir(base), relative);
    return file.isFile() && file.isExecutable() ? file.absoluteFilePath() : QString();
}

inline QStringList searchDirectories()
{
    QStringList paths;
    const auto entries = qEnvironmentVariable("PATH").split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (QString entry : entries) {
        if (entry.size() >= 2 && entry.front() == QLatin1Char('"') && entry.back() == QLatin1Char('"')) {
            entry = entry.mid(1, entry.size() - 2);
        }
        // An empty or relative PATH element must not bring an untrusted
        // working directory into the search for the default shell.
        if (QDir::isAbsolutePath(entry)) {
            paths.append(QDir::cleanPath(entry));
        }
    }
    return paths;
}

inline QString findOnPath(const QString &name)
{
    const QStringList paths = searchDirectories();
    return paths.isEmpty() ? QString() : QStandardPaths::findExecutable(name, paths);
}

inline QString gitBash()
{
    QStringList roots;
    // The Git for Windows installer records custom and per-user installation paths.
    for (const auto &key : {QStringLiteral("HKEY_CURRENT_USER\\SOFTWARE\\GitForWindows"), QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\GitForWindows")}) {
        const QSettings settings(key, QSettings::NativeFormat);
        roots << settings.value(QStringLiteral("InstallPath")).toString();
    }
    const QString git = findOnPath(QStringLiteral("git.exe"));
    if (!git.isEmpty()) {
        roots << QFileInfo(git).dir().absoluteFilePath(QStringLiteral(".."));
    }
    for (const auto &var : {"ProgramFiles", "ProgramFiles(x86)", "LOCALAPPDATA"}) {
        const auto base = qEnvironmentVariable(var);
        if (!base.isEmpty()) {
            roots << QDir(base).filePath(QStringLiteral("Git")) << QDir(base).filePath(QStringLiteral("Programs/Git"));
        }
    }
    for (const QString &root : std::as_const(roots)) {
        // bin/bash.exe can be a launcher. Start the actual shell for accurate
        // working directory, foreground process and tab close tracking.
        for (const auto &path : {QStringLiteral("usr/bin/bash.exe"), QStringLiteral("bin/bash.exe")}) {
            const QString executable = installedFile(root, path);
            if (!executable.isEmpty()) {
                return executable;
            }
        }
    }
    return {};
}

inline QString resolve(const QString &program)
{
    const QString command = QDir::fromNativeSeparators(program);
    if (command.isEmpty()) {
        return {};
    }

    // Honor explicit paths, including "./" and "../", without applying aliases.
    if (command.contains(QLatin1Char('/')) || command.contains(QLatin1Char(':'))) {
        const QFileInfo file(command);
        return QStandardPaths::findExecutable(file.fileName(), {file.absolutePath()});
    }

    QString name = command.toLower();
    if (name.endsWith(QLatin1String(".exe"))) {
        name.chop(4);
    }
    const auto windows = qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows"));
    if (name == QLatin1String("cmd")) {
        return installedFile(windows, QStringLiteral("System32/cmd.exe"));
    }
    if (name == QLatin1String("powershell")) {
        return installedFile(windows, QStringLiteral("System32/WindowsPowerShell/v1.0/powershell.exe"));
    }
    if (name == QLatin1String("pwsh")) {
        const auto installed = findOnPath(QStringLiteral("pwsh.exe"));
        if (!installed.isEmpty()) {
            return installed;
        }
        const auto system = installedFile(qEnvironmentVariable("ProgramFiles"), QStringLiteral("PowerShell/7/pwsh.exe"));
        if (!system.isEmpty()) {
            return system;
        }
        return installedFile(QCoreApplication::applicationDirPath(), QStringLiteral("shells/pwsh/pwsh.exe"));
    }
    if (name == QLatin1String("git-bash")) {
        return gitBash();
    }
    if (name == QLatin1String("ssh")) {
        const auto system = installedFile(windows, QStringLiteral("System32/OpenSSH/ssh.exe"));
        if (!system.isEmpty()) {
            return system;
        }
    }

    const QString executable = findOnPath(command);
    if (!executable.isEmpty()) {
        return executable;
    }
    if (name == QLatin1String("opencode")) {
        return installedFile(qEnvironmentVariable("LOCALAPPDATA"), QStringLiteral("Programs/@opencodedesktop/resources/opencode-cli.exe"));
    }
    if (name == QLatin1String("claude") || name == QLatin1String("codex")) {
        const auto native = installedFile(QDir::homePath(), QStringLiteral(".local/bin/") + name + QStringLiteral(".exe"));
        if (!native.isEmpty()) {
            return native;
        }
        return installedFile(qEnvironmentVariable("APPDATA"), QStringLiteral("npm/") + name + QStringLiteral(".cmd"));
    }
    return {};
}

inline QString defaultShell()
{
    for (const auto &name : {QStringLiteral("pwsh"), QStringLiteral("powershell"), QStringLiteral("cmd")}) {
        const auto executable = resolve(name);
        if (!executable.isEmpty()) {
            return executable;
        }
    }
    return {};
}

inline void addBundledTools(QStringList &environment)
{
    QString path = qEnvironmentVariable("PATH");
    for (const auto &entry : std::as_const(environment)) {
        if (entry.startsWith(QLatin1String("PATH="), Qt::CaseInsensitive)) {
            path = entry.mid(5);
        }
    }
    const QString previous = path;
    const QDir applicationDir(QCoreApplication::applicationDirPath());
    for (const auto &relative : {QStringLiteral("shells/pwsh"), QStringLiteral("shells/bin")}) {
        const QString dir = QDir::toNativeSeparators(applicationDir.filePath(relative));
        if (QDir(dir).exists() && !path.split(QLatin1Char(';')).contains(dir, Qt::CaseInsensitive)) {
            if (!path.isEmpty() && !path.endsWith(QLatin1Char(';'))) {
                path += QLatin1Char(';');
            }
            path += dir;
        }
    }
    if (path != previous) {
        environment << QStringLiteral("PATH=") + path;
    }
}
}

#endif
