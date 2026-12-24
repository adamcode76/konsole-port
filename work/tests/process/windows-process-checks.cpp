/*
    SPDX-FileCopyrightText: 2026 Konsole for Windows contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "ProcessInfo.h"
#include "SSHProcessInfo.h"
#include "ShellCommand.h"
#include "history/HistoryFile.h"
#include "ptyqt/windowscommandline.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTest>
#include <qt_windows.h>
#include <shellapi.h>

#include <cstdio>
#include <cstring>
#include <memory>

using namespace Konsole;

static QString systemDirectory()
{
    return QDir::fromNativeSeparators(qEnvironmentVariable("SystemRoot")) + QStringLiteral("/System32");
}

static QStringList historyFiles(const QString &root)
{
    return QDir(root).entryList({QStringLiteral("konsole-*.history")}, QDir::Files | QDir::Hidden | QDir::System);
}

static std::unique_ptr<ProcessInfo> inspect(qint64 pid, int shell = -1)
{
    return std::unique_ptr<ProcessInfo>(ProcessInfo::newInstance(int(pid), shell));
}

class WindowsProcessChecks final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void commandLines()
    {
        const QString command = QStringLiteral("C:\\Program Files\\PowerShell\\7\\pwsh.exe");
        QCOMPARE(ShellCommand(command, {}).command(), command);
        QCOMPARE(ShellCommand(QString()).arguments(), QStringList());
        QRandomGenerator random(77);
        const QString alphabet = QStringLiteral(" abA0\t_\\\"\\\"%%^\u4e2d\u00e9");
        for (int i = 0; i < 2000; ++i) {
            QStringList args{command, QStringLiteral(""), QStringLiteral("C:\\A B\\"), QStringLiteral("\"quoted\""), QStringLiteral("%PATH%")};
            for (int j = 0; j < 4; ++j) {
                QString arg;
                const int length = random.bounded(40);
                for (int k = 0; k < length; ++k) {
                    arg += alphabet.at(random.bounded(int(alphabet.size())));
                }
                args << arg;
            }
            const QString encoded = windowsCommandLine(args);
            QCOMPARE(ShellCommand(command, args).fullCommand(), encoded);
            QCOMPARE(ShellCommand(encoded).arguments(), args);
            int count = 0;
            auto native = CommandLineToArgvW(reinterpret_cast<const wchar_t *>(encoded.utf16()), &count);
            QVERIFY(native);
            QStringList decoded;
            for (int j = 0; j < count; ++j) {
                decoded << QString::fromWCharArray(native[j]);
            }
            LocalFree(native);
            QCOMPARE(decoded, args);
        }
    }

    void environment()
    {
        QVERIFY(qputenv("KONSOLE_UNIT_TEST_DIR", "X:\\Programs With Spaces"));
        QCOMPARE(ShellCommand::expand(QStringLiteral("$KONSOLE_UNIT_TEST_DIR")), QStringLiteral("X:\\Programs With Spaces"));
        QCOMPARE(ShellCommand::expand(QStringLiteral("%Konsole_Unit_Test_Dir%\\app.exe")), QStringLiteral("X:\\Programs With Spaces\\app.exe"));
        QCOMPARE(ShellCommand::expand(QStringLiteral("%KONSOLE_NONEXISTENT_FOR_TEST%")), QStringLiteral("%KONSOLE_NONEXISTENT_FOR_TEST%"));
        QVERIFY(qunsetenv("KONSOLE_UNIT_TEST_DIR"));
    }

    void clientMetadata_data()
    {
        QTest::addColumn<QString>("program");
        QTest::newRow("native") << (systemDirectory() + QStringLiteral("/cmd.exe"));
        const auto wow64 = QDir::fromNativeSeparators(qEnvironmentVariable("SystemRoot")) + QStringLiteral("/SysWOW64/cmd.exe");
        if (QFile::exists(wow64)) {
            QTest::newRow("wow64") << wow64;
        }
    }

    void clientMetadata()
    {
        QFETCH(QString, program);
        QTemporaryDir home;
        QVERIFY(home.isValid());
        const QString childDir = home.path() + QStringLiteral("/folder (1) \u03bb \u4e2d");
        QVERIFY(QDir().mkpath(childDir));
        QProcess child;
        child.setWorkingDirectory(childDir);
        child.start(program, {QStringLiteral("/d"), QStringLiteral("/q")});
        QVERIFY(child.waitForStarted(5000));
        auto info = inspect(child.processId());
        QVERIFY(info->isValid());
        bool ok = false;
        QCOMPARE(info->parentPid(&ok), int(GetCurrentProcessId()));
        QVERIFY(ok);
        QCOMPARE(info->name(&ok), QStringLiteral("cmd"));
        QVERIFY(ok);
        QCOMPARE(info->userHomeDir(), QDir::homePath());
        QVERIFY(!info->userName().isEmpty());
        info->userId(&ok);
        QVERIFY(ok);
        QCOMPARE(info->currentDir(&ok), childDir);
        QVERIFY(ok);
        QCOMPARE(info->formatShortDir(childDir), QStringLiteral("folder (1) \u03bb \u4e2d"));
        QCOMPARE(info->formatShortDir(QStringLiteral("C:/")), QStringLiteral("C:/"));
        child.write("cd ..\r\n");
        QTRY_VERIFY_WITH_TIMEOUT((info->update(), info->validCurrentDir() == home.path()), 5000);
        child.write("exit\r\n");
        QVERIFY(child.waitForFinished(5000));
        QCOMPARE(child.exitCode(), 0);
    }

    void processTree()
    {
        QProcess shell;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("KONSOLE_TEST_CHILD"), QDir::toNativeSeparators(QCoreApplication::applicationFilePath()));
        shell.setProcessEnvironment(environment);
        shell.start(systemDirectory() + QStringLiteral("/cmd.exe"), {QStringLiteral("/d"), QStringLiteral("/q")});
        QVERIFY(shell.waitForStarted(5000));
        const int pid = int(shell.processId());
        QCOMPARE(ProcessInfo::foregroundProcessId(pid), pid);
        QVERIFY(!inspect(GetCurrentProcessId())->isValid());
        QVERIFY(!inspect(0)->isValid());
        shell.write("\"%KONSOLE_TEST_CHILD%\" --hold\r\n");
        QTRY_VERIFY_WITH_TIMEOUT(ProcessInfo::foregroundProcessId(pid) != pid, 5000);
        const int active = ProcessInfo::foregroundProcessId(pid);
        auto info = inspect(active, pid);
        QVERIFY(info->isValid());
        bool ok = false;
        QCOMPARE(info->parentPid(&ok), pid);
        QVERIFY(ok);
        QCOMPARE(info->name(&ok), QStringLiteral("windows-process-checks"));
        QVERIFY(ok);
        QVERIFY(!inspect(active)->isValid());
        QVERIFY(!inspect(active, int(GetCurrentProcessId()))->isValid());
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 10000; ++i) {
            QCOMPARE(ProcessInfo::foregroundProcessId(pid), active);
        }
        qInfo() << "10,000 repeated foreground lookups (ms)" << timer.elapsed();
        shell.write("finish\r\n");
        QTRY_COMPARE_WITH_TIMEOUT(ProcessInfo::foregroundProcessId(pid), pid, 5000);
        shell.write("exit\r\n");
        QVERIFY(shell.waitForFinished(5000));
    }

    void sshMetadata()
    {
        QString ssh = systemDirectory() + QStringLiteral("/OpenSSH/ssh.exe");
        if (!QFile::exists(ssh)) {
            ssh = QStandardPaths::findExecutable(QStringLiteral("ssh.exe"));
        }
        if (ssh.isEmpty()) {
            QSKIP("An OpenSSH client is required");
        }
        // A local TCP listener leaves OpenSSH waiting for a banner. No
        // external server, authentication, keys, or prompts are involved.
        QTcpServer local;
        QVERIFY(local.listen(QHostAddress::LocalHost, 0));
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QFile config(directory.path() + QStringLiteral("/test config"));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.close();
        QProcess client;
        const auto port = QString::number(local.serverPort());
        client.start(ssh, {QStringLiteral("-F"), config.fileName(), QStringLiteral("-o"), QStringLiteral("BatchMode=yes"), QStringLiteral("-p"),
                           port, QStringLiteral("tester@127.0.0.1"), QStringLiteral("echo sample")});
        QVERIFY(client.waitForStarted(5000));
        QVERIFY2(local.waitForNewConnection(5000), client.readAllStandardError().constData());
        auto info = inspect(client.processId());
        QVERIFY(info->isValid());
        info->refreshArguments();
        SSHProcessInfo host(*info);
        QCOMPARE(host.userName(), QStringLiteral("tester"));
        QCOMPARE(host.host(), QStringLiteral("127.0.0.1"));
        QCOMPARE(host.command(), QStringLiteral("echo sample"));
        QCOMPARE(host.port(), port);
        QCOMPARE(host.format(QStringLiteral("%U%H %h %c")), QStringLiteral("tester@127.0.0.1:%1 127.0.0.1 echo sample").arg(port));
        client.kill();
        QVERIFY(client.waitForFinished(5000));
    }

    void scrollback()
    {
        const auto root = QDir::tempPath();
        const auto before = historyFiles(root);
        {
            HistoryFile file;
            constexpr int count = 50000;
            constexpr int width = 96;
            QByteArray payload(width, char(0x81));
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < count; ++i) {
                std::memcpy(payload.data(), &i, sizeof(i));
                file.add(payload.constData(), width);
            }
            qInfo() << "50,000 scrollback appends (ms)" << timer.elapsed();
            QCOMPARE(file.len(), qint64(count * width));
            QCOMPARE(historyFiles(root).size(), before.size() + 1);
            file.map();
            int expected = 76543;
            file.set(reinterpret_cast<char *>(&expected), sizeof(expected), 40 * width);
            timer.restart();
            for (int i = count - 1; i >= 0; --i) {
                int actual = -1;
                file.get(reinterpret_cast<char *>(&actual), sizeof(actual), i * width);
                QCOMPARE(actual, i == 40 ? expected : i);
            }
            qInfo() << "50,000 mapped scrollback reads (ms)" << timer.elapsed();
            int untouched = 22;
            file.get(reinterpret_cast<char *>(&untouched), sizeof(untouched), file.len());
            QCOMPARE(untouched, 22);
            file.removeLast(width);
            file.add(payload.constData(), width);
            QCOMPARE(file.len(), qint64(2 * width));
            QByteArray actual(width, 0);
            file.get(actual.data(), width, width);
            QCOMPARE(actual, payload);
        }
        QCOMPARE(historyFiles(root), before);
    }

    void scrollbackAbnormalExit()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        auto env = QProcessEnvironment::systemEnvironment();
        const QString path = QDir::toNativeSeparators(root.path());
        env.insert(QStringLiteral("TEMP"), path);
        env.insert(QStringLiteral("TMP"), path);
        QProcess child;
        child.setProcessEnvironment(env);
        child.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--hold-history")});
        QVERIFY(child.waitForStarted(5000));
        QVERIFY(child.waitForReadyRead(5000));
        QCOMPARE(child.readLine().trimmed(), QByteArray("READY"));
        const auto files = historyFiles(root.path());
        QCOMPARE(files.size(), 1);
        QFile otherReader(root.filePath(files.front()));
        QVERIFY(!otherReader.open(QIODevice::ReadOnly));
        child.kill();
        QVERIFY(child.waitForFinished(5000));
        QTRY_VERIFY_WITH_TIMEOUT(historyFiles(root.path()).isEmpty(), 5000);
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    if (app.arguments().contains(QStringLiteral("--hold-history")) || app.arguments().contains(QStringLiteral("--hold"))) {
        std::unique_ptr<HistoryFile> history;
        if (app.arguments().contains(QStringLiteral("--hold-history"))) {
            history = std::make_unique<HistoryFile>();
            history->add("test", 4);
            history->map();
        }
        puts("READY");
        fflush(stdout);
        char line[128];
        return std::fgets(line, sizeof(line), stdin) ? 0 : 1;
    }
    WindowsProcessChecks checks;
    return QTest::qExec(&checks, argc, argv);
}

#include "windows-process-checks.moc"
