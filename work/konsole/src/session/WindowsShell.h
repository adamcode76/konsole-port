/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef KONSOLE_WINDOWSSHELL_H
#define KONSOLE_WINDOWSSHELL_H

#include <QDir>
#include <QFileInfo>
#include <QString>
#include <QSysInfo>
#include <QUrl>

namespace Konsole::WindowsShell
{
enum class Kind {
    PowerShell,
    CommandPrompt,
    Posix,
};

inline Kind kind(const QString &program)
{
    const QString name = QFileInfo(QDir::fromNativeSeparators(program)).completeBaseName().toLower();
    if (name == QLatin1String("cmd")) {
        return Kind::CommandPrompt;
    }
    if (name == QLatin1String("pwsh") || name == QLatin1String("powershell")) {
        return Kind::PowerShell;
    }
    return Kind::Posix;
}

// These strings are typed into the interactive shell, so CreateProcess quoting
// (used for starting a session) would not be appropriate here.
inline QString quoteArgument(const QString &program, const QString &arg)
{
    for (const auto c : arg) {
        if (c.category() == QChar::Other_Control) {
            return {};
        }
    }

    switch (kind(program)) {
    case Kind::PowerShell: {
        QString result = QStringLiteral("'");
        for (const auto c : arg) {
            // PowerShell treats typographic single quotes as delimiters too.
            if (c == QLatin1Char('\'') || (c.unicode() >= 0x2018 && c.unicode() <= 0x201b)) {
                result += c;
            }
            result += c;
        }
        return result + QLatin1Char('\'');
    }
    case Kind::CommandPrompt:
        // cmd expands environment variables even inside double quotes.
        if (arg.contains(QLatin1Char('"')) || arg.count(QLatin1Char('%')) > 1 || arg.count(QLatin1Char('!')) > 1) {
            return {};
        }
        return QLatin1Char('"') + arg + QLatin1Char('"');
    case Kind::Posix:
        return QLatin1Char('\'') + QString(arg).replace(QLatin1Char('\''), QStringLiteral("'\\''")) + QLatin1Char('\'');
    }
    return {};
}

inline QString quotePath(const QString &program, const QString &path)
{
    if (path.isEmpty()) {
        return {};
    }
    // Git for Windows accepts C:/... paths directly.
    return quoteArgument(program, kind(program) == Kind::Posix ? QDir::fromNativeSeparators(path) : QDir::toNativeSeparators(path));
}

inline QString changeDirectoryCommand(const QString &program, const QString &path)
{
    const QString argument = quotePath(program, path);
    if (argument.isEmpty()) {
        return {};
    }

    switch (kind(program)) {
    case Kind::PowerShell:
        return QStringLiteral("Set-Location -LiteralPath ") + argument;
    case Kind::CommandPrompt:
        return QStringLiteral("cd /d ") + argument;
    case Kind::Posix:
        return QStringLiteral("cd -- ") + argument;
    }
    return {};
}

// OSC 7 may come from a remote process. Never probe network shares or open a
// remote working directory as a side effect of displaying a terminal sequence.
inline QUrl localWorkingUrl(const QString &value)
{
    QUrl url = QUrl::fromEncoded(value.toUtf8());
    const auto host = url.host();
    if (!url.isLocalFile() || (!host.isEmpty() && host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) != 0
                               && host.compare(QSysInfo::machineHostName(), Qt::CaseInsensitive) != 0)) {
        return {};
    }

    url.setHost(QString());
    QString path = QDir::fromNativeSeparators(url.toLocalFile());
    // MSYS shells can report /c/Users/alice instead of C:/Users/alice.
    if (path.size() >= 2 && path[0] == QLatin1Char('/') && (path.size() == 2 || path[2] == QLatin1Char('/'))) {
        path = path[1].toUpper() + QStringLiteral(":/") + path.mid(3);
    }
    if (path.size() < 3 || path[0].toUpper() < QLatin1Char('A') || path[0].toUpper() > QLatin1Char('Z') || path[1] != QLatin1Char(':')
        || path[2] != QLatin1Char('/') || path.contains(QChar::Null)) {
        return {};
    }

    return QUrl::fromLocalFile(QDir::cleanPath(path));
}
}

#endif
