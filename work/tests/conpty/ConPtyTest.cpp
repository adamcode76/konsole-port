/*
    SPDX-FileCopyrightText: 2026 Konsole for Windows contributors
    SPDX-License-Identifier: MIT
*/
#include "conptyprocess.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <qt_windows.h>

namespace
{
QString fixture()
{
    return QCoreApplication::applicationDirPath() + QStringLiteral("/conpty_fixture.exe");
}

struct Terminal {
    ConPtyProcess process;
    QSignalSpy exits{&process, &IPtyProcess::exited};
    QByteArray bytes;
    qsizetype largestBlock = 0;
    int notifications = 0;
    bool emptyNotification = false;
    bool outputAfterExit = false;

    Terminal()
    {
        QObject::connect(&process, &IPtyProcess::readyRead, &process, [this] {
            const auto data = process.readAll();
            largestBlock = qMax(largestBlock, data.size());
            emptyNotification |= data.isEmpty();
            outputAfterExit |= !exits.isEmpty();
            ++notifications;
            const auto begin = qMax<qsizetype>(0, bytes.size() - 3);
            bytes += data;
            if (bytes.indexOf("\033[6n", begin) >= 0) {
                process.write(QByteArrayLiteral("\033[1;1R")); // respond to cursor-position request
            }
        });
    }

    bool launch(const QString &mode)
    {
        return process.startProcess(fixture(), {mode}, QDir::currentPath(), {}, 96, 30);
    }
};

DWORD handleCount()
{
    DWORD count = 0;
    GetProcessHandleCount(GetCurrentProcess(), &count);
    return count;
}
}

class ConPtyTest final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void launchAndEnvironment()
    {
        QTemporaryDir dir(QDir::tempPath() + QStringLiteral("/Konsole \u00e9 XXXXXX"));
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(QStringLiteral("test \u5317\u4eac.exe"));
        QVERIFY(QFile::copy(fixture(), path));
        const QStringList args{QStringLiteral("args"),
                               QStringLiteral("two words"),
                               QString(),
                               QStringLiteral("x\\\"y"),
                               QStringLiteral("end slash\\"),
                               QStringLiteral("\u5317\u4eac-\u00e9")};
        const QStringList env{QStringLiteral("KONSOLE_TEST_CWD=") + QDir::toNativeSeparators(dir.path()),
                              QStringLiteral("KONSOLE_TEST_KEY=ignored"),
                              QStringLiteral("konsole_test_key=\u00e9=override")};
        Terminal t;
        QVERIFY(t.process.isAvailable());
        QVERIFY2(t.process.startProcess(path, args, dir.path(), env, 96, 30), qPrintable(t.process.lastError()));
        QVERIFY(t.process.pid() > 0);
        qInfo().noquote() << t.process.dumpDebugInfo();
#ifdef EXPECT_OPENCONSOLE
        QVERIFY(t.process.dumpDebugInfo().contains(QStringLiteral("OpenConsole")));
#else
        QVERIFY(t.process.dumpDebugInfo().contains(QStringLiteral("system")));
#endif
        QTRY_COMPARE_WITH_TIMEOUT(t.exits.count(), 1, 5000);
        QCOMPARE(t.process.exitCode(), 17);
        QCOMPARE(t.process.pid(), 0);
        QVERIFY2(t.bytes.contains("ARGV_OK \xe5\x8c\x97\xe4\xba\xac \xc3\xa9"), t.bytes.constData());
        QVERIFY(!t.outputAfterExit);
        QVERIFY(!t.emptyNotification);
    }

    void failedLaunchIsRecoverable()
    {
        Terminal t;
        QVERIFY(!t.process.startProcess(QStringLiteral("missing-konsole-client-absent.exe"), {}, {}, {}, 90, 22));
        QVERIFY(!t.process.startProcess(fixture(), {}, {}, {}, 0, 20));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (int i = 0; i < 4; ++i) {
            QVERIFY(!t.process.startProcess(fixture(), {}, dir.filePath(QStringLiteral("missing")), {}, 100, 24));
            QVERIFY2(t.process.lastError().contains(QStringLiteral("CreateProcessW")), qPrintable(t.process.lastError()));
            QCOMPARE(t.process.pid(), 0);
        }
        QCOMPARE(t.exits.count(), 0);
        QVERIFY2(t.launch(QStringLiteral("exit")), qPrintable(t.process.lastError()));
        QTRY_COMPARE_WITH_TIMEOUT(t.exits.count(), 1, 5000);
        QCOMPARE(t.process.exitCode(), 19);
        QVERIFY2(t.bytes.contains("FINISH_NOW"), t.bytes.constData());
    }

    void interactiveInputAndResize()
    {
        Terminal t;
        QVERIFY2(t.launch(QStringLiteral("interact")), qPrintable(t.process.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(t.bytes.contains("ACTIVE_PROMPT"), 5000);
        QVERIFY(!t.process.resize(0, 30));
        QCOMPARE(t.process.write(QByteArrayLiteral("size\r")), 5);
        QTRY_VERIFY_WITH_TIMEOUT(t.bytes.contains("SIZE=96x30"), 5000);
        QVERIFY(t.process.resize(122, 41));
        for (int attempt = 0; attempt < 10 && !t.bytes.contains("SIZE=122x41"); ++attempt) {
            t.process.write(QByteArrayLiteral("size\r"));
            QTest::qWait(50);
        }
        QVERIFY2(t.bytes.contains("SIZE=122x41"), t.bytes.constData());
        t.process.write(QByteArrayLiteral("\xe5\x8c\x97\xe4\xba\xac-\xc3\xa9\r"));
        QTRY_VERIFY_WITH_TIMEOUT(t.bytes.contains("UTF8_OK"), 5000);
        t.process.write(QByteArrayLiteral("quit\r"));
        QTRY_COMPARE_WITH_TIMEOUT(t.exits.count(), 1, 5000);
        QCOMPARE(t.process.exitCode(), 0);
        QVERIFY2(t.bytes.contains("FINAL_OUTPUT"), t.bytes.constData());
        QVERIFY(!t.outputAfterExit);
    }

    void clearPreservesPrompt()
    {
        Terminal t;
        QVERIFY2(t.launch(QStringLiteral("interact")), qPrintable(t.process.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(t.bytes.contains("ACTIVE_PROMPT"), 5000);
        t.process.clearScreen();
        QTest::qWait(250); // let the separate control stream reach the host
        t.process.write(QByteArrayLiteral("clear\rquit\r"));
        QTRY_COMPARE_WITH_TIMEOUT(t.exits.count(), 1, 5000);
        QVERIFY2(t.bytes.contains("CLEAR_OK"), t.bytes.constData());
        QCOMPARE(t.process.exitCode(), 0);
    }

    void ctrlCInterruptsClient()
    {
        Terminal t;
        QVERIFY2(t.launch(QStringLiteral("interrupt")), qPrintable(t.process.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(t.bytes.contains("INTERRUPT_READY"), 5000);
        t.process.write(QByteArrayLiteral("\x03"));
        QTRY_COMPARE_WITH_TIMEOUT(t.exits.count(), 1, 7000);
        QCOMPARE(t.process.exitCode(), 0);
        QVERIFY2(t.bytes.contains("INTERRUPT_OK"), t.bytes.constData());
    }

    void largePasteDoesNotBlockGui()
    {
        Terminal t;
        QVERIFY2(t.launch(QStringLiteral("paste")), qPrintable(t.process.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(t.bytes.contains("PASTE_READY"), 5000);
        QByteArray paste(262144, Qt::Uninitialized);
        for (qsizetype i = 0; i < paste.size(); ++i) {
            paste[i] = char('a' + (i % 26));
        }
        QElapsedTimer timer;
        timer.start();
        QCOMPARE(t.process.write(paste), paste.size());
        const auto elapsed = timer.nsecsElapsed();
        qInfo() << "Queued 256 KiB in" << elapsed / 1000 << "us";
        QVERIFY(elapsed < 150000000);
        QTRY_COMPARE_WITH_TIMEOUT(t.exits.count(), 1, 15000);
        QCOMPARE(t.process.exitCode(), 0);
        QVERIFY2(t.bytes.contains("PASTE_OK"), t.bytes.constData());
    }

    void sustainedOutputAndEof()
    {
        Terminal t;
        QVERIFY2(t.launch(QStringLiteral("bulk")), qPrintable(t.process.lastError()));
        QTRY_COMPARE_WITH_TIMEOUT(t.exits.count(), 1, 15000);
        QCOMPARE(t.process.exitCode(), 0);
        qInfo() << "Received" << t.bytes.size() << "bytes via" << t.notifications << "notifications, largest" << t.largestBlock;
        QVERIFY(t.bytes.size() > 65536);
        QVERIFY(t.largestBlock <= 65536);
        QVERIFY(t.bytes.contains("BULK_END"));
        QVERIFY(!t.outputAfterExit);
        QVERIFY(!t.emptyNotification);
    }

    void shutdownAndRestart()
    {
        Terminal t;
        for (const bool force : {false, true}) {
            t.bytes.clear();
            t.exits.clear();
            QVERIFY2(t.launch(QStringLiteral("interact")), qPrintable(t.process.lastError()));
            QTRY_VERIFY_WITH_TIMEOUT(t.bytes.contains("ACTIVE_PROMPT"), 5000);
            QVERIFY(!t.launch(QStringLiteral("exit")));
            const auto process = OpenProcess(SYNCHRONIZE, FALSE, DWORD(t.process.pid()));
            QVERIFY(process);
            if (force) {
                QVERIFY(t.process.kill());
            } else {
                t.process.close();
                t.process.close();
            }
            QTRY_COMPARE_WITH_TIMEOUT(t.exits.count(), 1, 10000);
            const auto state = WaitForSingleObject(process, 1000);
            CloseHandle(process);
            QCOMPARE(state, WAIT_OBJECT_0);
            QCOMPARE(t.process.pid(), 0);
            QCOMPARE(t.process.write(QByteArrayLiteral("after")), 0);
            QTest::qWait(75);
            QCOMPARE(t.exits.count(), 1);
        }
    }

    void abruptDestruction()
    {
        const auto before = handleCount();
        for (int i = 0; i < 10; ++i) {
            Terminal t;
            QVERIFY2(t.launch(QStringLiteral("bulk")), qPrintable(t.process.lastError()));
            if (i < 3) {
                // The reader must be able to unblock from backpressure even
                // when destruction happens without another Qt event.
                QThread::msleep(60);
            }
        }
        QCoreApplication::processEvents();
        const auto after = handleCount();
        qInfo() << "Process handles before / after 10 abrupt closures:" << before << after;
        QVERIFY(after <= before + 4);
    }

    void commandAndBatchWrappers()
    {
        QTemporaryDir dir(QDir::tempPath() + QStringLiteral("/Konsole wrapper XXXXXX"));
        QVERIFY(dir.isValid());
        QFile batch(dir.filePath(QStringLiteral("npm wrapper.cmd")));
        QVERIFY(batch.open(QFile::WriteOnly));
        batch.write("@echo off\r\necho BATCH_%~1_%~2\r\nexit /b 24\r\n");
        batch.close();

        Terminal t;
        QVERIFY2(t.process.startProcess(batch.fileName(), {QStringLiteral("two words"), QStringLiteral("--version")}, dir.path(), {}, 96, 30),
                 qPrintable(t.process.lastError()));
        QTRY_COMPARE_WITH_TIMEOUT(t.exits.count(), 1, 5000);
        QCOMPARE(t.process.exitCode(), 24);
        QVERIFY2(t.bytes.contains("BATCH_two words_--version"), t.bytes.constData());

        const QStringList command{QStringLiteral("/d"), QStringLiteral("/c"), QStringLiteral("echo \"CMD_OK\" && exit /b 18")};
        QVERIFY2(t.process.startProcess(QStringLiteral("cmd.exe"), command, dir.path(), {}, 96, 30), qPrintable(t.process.lastError()));
        QTRY_COMPARE_WITH_TIMEOUT(t.exits.count(), 2, 5000);
        QCOMPARE(t.process.exitCode(), 18);
        QVERIFY2(t.bytes.contains("\"CMD_OK\""), t.bytes.constData());
    }

    void nodeRecognizesTerminal()
    {
        const auto node = QStandardPaths::findExecutable(QStringLiteral("node.exe"));
        if (node.isEmpty()) {
            QSKIP("Node.js is not installed");
        }
        const QStringList args{QStringLiteral("-e"),
                               QStringLiteral("console.log('TTY='+[process.stdin.isTTY,process.stdout.isTTY,process.stderr.isTTY].join(','))")};
        Terminal t;
        QVERIFY2(t.process.startProcess(node, args, {}, {}, 96, 30), qPrintable(t.process.lastError()));
        QTRY_COMPARE_WITH_TIMEOUT(t.exits.count(), 1, 10000);
        QCOMPARE(t.process.exitCode(), 0);
        QVERIFY2(t.bytes.contains("TTY=true,true,true"), t.bytes.constData());
    }
};

QTEST_GUILESS_MAIN(ConPtyTest)
#include "ConPtyTest.moc"
