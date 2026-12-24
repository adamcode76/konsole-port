/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include "session/WindowsShell.h"
#include "sshconfigurationdata.h"

namespace Konsole::WindowsShell
{
// The action types a command into an existing session. Use the active
// shell's quoting rules, not the rules CreateProcess uses for argv.
inline QString sshCommand(const QString &program, const SSHConfigurationData &data)
{
    QString command = QStringLiteral("ssh ");
    QString destination = data.name;
    if (!data.useSshConfig) {
        if (data.host.isEmpty()) {
            return {};
        }
        if (!data.sshKey.isEmpty()) {
            const auto key = quotePath(program, data.sshKey);
            if (key.isEmpty()) {
                return {};
            }
            command += QStringLiteral("-i ") + key + u' ';
        }
        if (!data.port.isEmpty()) {
            bool ok = false;
            const auto port = data.port.toUShort(&ok);
            if (!ok || !port) {
                return {};
            }
            command += QStringLiteral("-p ") + QString::number(port) + u' ';
        }
        destination = data.username.isEmpty() ? data.host : data.username + u'@' + data.host;
    }
    const auto host = quoteArgument(program, destination);
    if (destination.isEmpty() || destination.startsWith(u'-') || host.isEmpty()) {
        return {};
    }
    command += QStringLiteral("-- ") + host;
    if (kind(program) == Kind::CommandPrompt && (command.count(u'%') > 1 || command.count(u'!') > 1)) {
        return {};
    }
    return command;
}
}
