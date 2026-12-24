/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "../plugins/SSHManager/WindowsSshCommand.h"
#include "../session/WindowsShell.h"

#include <QTest>

using namespace Konsole::WindowsShell;

class WindowsShellTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void changeDirectory()
    {
        QCOMPARE(changeDirectoryCommand(QStringLiteral("C:/Program Files/PowerShell/7/pwsh.exe"), QStringLiteral("D:/A $var/a'b")),
                 QStringLiteral("Set-Location -LiteralPath 'D:\\A $var\\a''b'"));
        QCOMPARE(changeDirectoryCommand(QStringLiteral("powershell"), QStringLiteral("C:/M\u2019s Files")),
                 QStringLiteral("Set-Location -LiteralPath 'C:\\M\u2019\u2019s Files'"));
        QCOMPARE(changeDirectoryCommand(QStringLiteral("C:\\Windows\\System32\\CMD.EXE"), QStringLiteral("D:/Code & Tests")),
                 QStringLiteral("cd /d \"D:\\Code & Tests\""));
        QCOMPARE(changeDirectoryCommand(QStringLiteral("bash.exe"), QStringLiteral("D:\\a'b\\src")),
                 QStringLiteral("cd -- 'D:/a'\\''b/src'"));
        QCOMPARE(changeDirectoryCommand(QStringLiteral("git-bash"), QStringLiteral("C:/\u6771\u4eac")),
                 QStringLiteral("cd -- 'C:/\u6771\u4eac'"));
    }

    void rejectControlCharacters()
    {
        for (const QString &shell : {QStringLiteral("pwsh"), QStringLiteral("cmd"), QStringLiteral("bash")}) {
            for (const auto control : {u'\r', u'\n', u'\0', u'\x1b'}) {
                const QString path = QStringLiteral("D:/src") + control + QStringLiteral("dir");
                QVERIFY(quoteArgument(shell, path).isEmpty());
                QVERIFY(changeDirectoryCommand(shell, path).isEmpty());
            }
        }
        QVERIFY(quoteArgument(QStringLiteral("cmd"), QStringLiteral("%TEMP%")).isEmpty());
        QVERIFY(quoteArgument(QStringLiteral("cmd"), QStringLiteral("!TEMP!")).isEmpty());
        QVERIFY(quoteArgument(QStringLiteral("cmd"), QStringLiteral("\" & dir")).isEmpty());
    }

    void directoryUrl()
    {
        QCOMPARE(localWorkingUrl(QStringLiteral("file:///C:/Program%20Files")).toLocalFile(), QStringLiteral("C:/Program Files"));
        QCOMPARE(localWorkingUrl(QStringLiteral("file:///c/Users")).toLocalFile(), QStringLiteral("C:/Users"));
        QCOMPARE(localWorkingUrl(QStringLiteral("file://localhost/C:/src/%23a%25")).toLocalFile(), QStringLiteral("C:/src/#a%"));
        QVERIFY(localWorkingUrl(QStringLiteral("file://untrusted/C:/Users")).isEmpty());
        QVERIFY(localWorkingUrl(QStringLiteral("file:////untrusted/share")).isEmpty());
        QVERIFY(localWorkingUrl(QStringLiteral("file:///C:/bad%00dir")).isEmpty());
        QVERIFY(localWorkingUrl(QStringLiteral("https://example.org/path")).isEmpty());
    }

    void sshManager()
    {
        SSHConfigurationData entry;
        entry.host = QStringLiteral("localhost");
        entry.port = QStringLiteral("22");
        entry.username = QStringLiteral("test");
        entry.sshKey = QStringLiteral("C:/Key Files/Mary's.key");
        QCOMPARE(sshCommand(QStringLiteral("pwsh"), entry), QStringLiteral("ssh -i 'C:\\Key Files\\Mary''s.key' -p 22 -- 'test@localhost'"));
        QCOMPARE(sshCommand(QStringLiteral("cmd"), entry), QStringLiteral("ssh -i \"C:\\Key Files\\Mary's.key\" -p 22 -- \"test@localhost\""));
        QCOMPARE(sshCommand(QStringLiteral("bash"), entry), QStringLiteral("ssh -i 'C:/Key Files/Mary'\\''s.key' -p 22 -- 'test@localhost'"));
        entry.port = QStringLiteral("65536");
        QVERIFY(sshCommand(QStringLiteral("pwsh"), entry).isEmpty());
        entry.useSshConfig = true;
        entry.name = QStringLiteral("my-alias");
        QCOMPARE(sshCommand(QStringLiteral("pwsh"), entry), QStringLiteral("ssh -- 'my-alias'"));
        entry.name = QStringLiteral("-invalid");
        QVERIFY(sshCommand(QStringLiteral("bash"), entry).isEmpty());
        entry.name = QStringLiteral("host\nsecond-line");
        QVERIFY(sshCommand(QStringLiteral("cmd"), entry).isEmpty());
    }
};

QTEST_GUILESS_MAIN(WindowsShellTest)

#include "WindowsShellTest.moc"
