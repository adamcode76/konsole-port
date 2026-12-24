/*
    SPDX-FileCopyrightText: 2026 Konsole for Windows contributors
    SPDX-License-Identifier: MIT
*/

#pragma once

#include <QStringList>

// Encode argv for CreateProcessW and the Windows C runtime. This is also the
// format KShell::splitArgs reads on Windows. There is no intervening cmd.exe.
inline QString windowsCommandLine(const QStringList &argv)
{
    QString result;
    for (const QString &arg : argv) {
        if (!result.isEmpty()) {
            result += u' ';
        }

        if (!arg.isEmpty() && !arg.contains(u' ') && !arg.contains(u'\t') && !arg.contains(u'"')) {
            result += arg;
            continue;
        }

        result += u'"';
        qsizetype backslashes = 0;
        for (const QChar ch : arg) {
            if (ch == u'\\') {
                ++backslashes;
                continue;
            }
            // A run before a literal quote needs 2*n+1 backslashes. All
            // other runs except the one before the closing quote are literal.
            if (ch == u'"') {
                backslashes = 2 * backslashes + 1;
            }
            if (backslashes) {
                result += QString(backslashes, u'\\');
                backslashes = 0;
            }
            result += ch;
        }
        if (backslashes) {
            result += QString(2 * backslashes, u'\\');
        }
        result += u'"';
    }
    return result;
}
