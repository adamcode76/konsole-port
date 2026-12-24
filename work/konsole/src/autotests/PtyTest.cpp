/*
    SPDX-FileCopyrightText: 2008 Robert Knight <robertknight@gmail.com>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

// Own
#include "PtyTest.h"

// Qt
#include <QSize>
#include <QStringList>
#include <QTest>
#ifdef Q_OS_WIN
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#endif

using namespace Konsole;

void PtyTest::init()
{
}

void PtyTest::cleanup()
{
}

void PtyTest::testFlowControl()
{
    Pty pty;
    const bool input = true;
    pty.setFlowControlEnabled(input);
    const bool output = pty.flowControlEnabled();
#ifdef Q_OS_WIN
    // ConPTY has no termios IXON. Ctrl+S and Ctrl+Q must reach the client.
    QVERIFY(!output);
#else
    QCOMPARE(output, input);
#endif
}

void PtyTest::testEraseChar()
{
    Pty pty;
    const char input = 'x';
    pty.setEraseChar(input);
    const char output = pty.eraseChar();
    QCOMPARE(output, input);
}

#ifdef Q_OS_WIN
void PtyTest::testCloseRunningProgram()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto cmd = QStandardPaths::findExecutable(QStringLiteral("cmd.exe"));
    QVERIFY(!cmd.isEmpty());
    Pty pty;
    QSignalSpy finished(&pty, &Pty::finished);
    QVERIFY(finished.isValid());
    QCOMPARE(pty.start(cmd, {QStringLiteral("/d"), QStringLiteral("/q")}, dir.path(), {}, 80, 25), 0);
    QVERIFY(pty.isRunning());
    pty.closePty();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 6000);
    QVERIFY(!pty.isRunning());
    pty.closePty();
    QCoreApplication::processEvents();
    QCOMPARE(finished.size(), 1);
}

void PtyTest::testFailedLaunch()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Pty pty;
    QSignalSpy finished(&pty, &Pty::finished);
    QVERIFY(pty.start(dir.filePath(QStringLiteral("missing.exe")), {}, dir.path(), {}, 80, 25) != 0);
    QVERIFY(!pty.errorString().isEmpty());
    QVERIFY(!pty.isRunning());
    pty.closePty();
    QCoreApplication::processEvents();
    QVERIFY(finished.isEmpty());
}
#else
void PtyTest::testUseUtmp()
{
    Pty pty;
    const bool input = true;
    pty.setUseUtmp(input);
    const bool output = pty.isUseUtmp();
    QCOMPARE(output, input);
}
#endif

void PtyTest::testWindowSize()
{
    Pty pty;
    QSize input(80, 40);
    QSize pxInput(80 * 8, 40 * 16);
    pty.setWindowSize(input.width(), input.height(), pxInput.width(), pxInput.height());
    QSize output = pty.windowSize();
    QCOMPARE(output, input);
    QSize pxOutput = pty.pixelSize();
    QCOMPARE(pxOutput, pxInput);
}

void PtyTest::testRunProgram()
{
#ifdef Q_OS_WIN
    const auto cmd = QStandardPaths::findExecutable(QStringLiteral("cmd.exe"));
    QVERIFY(!cmd.isEmpty());
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QByteArray received;
    QByteArray atExit;
    Pty pty;
    connect(&pty, &Pty::receivedData, this, [&received](const char *data, int length) {
        received.append(data, length);
    });
    connect(&pty, &Pty::finished, this, [&] {
        atExit = received;
    });
    QSignalSpy finished(&pty, &Pty::finished);
    const QStringList env{QStringLiteral("KONSOLE_PTY_TEST=konsole-pty-output")};
    QCOMPARE(pty.start(cmd, {QStringLiteral("/d"), QStringLiteral("/q")}, dir.path(), env, 80, 25), 0);
    QVERIFY(pty.shellProcessId() > 0);
    QCOMPARE(pty.windowSize(), QSize(80, 25));
    pty.setWindowSize(100, 32, 800, 512);
    QCOMPARE(pty.windowSize(), QSize(100, 32));
    QCOMPARE(pty.pixelSize(), QSize(800, 512));
    pty.sendData("echo %KONSOLE_PTY_TEST%\r");
    pty.sendData("exit 17\r");
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 6000);
    QVERIFY2(atExit.contains("konsole-pty-output"), atExit.constData());
    QCOMPARE(finished.constFirst().at(0).toInt(), 17);
    QCOMPARE(finished.constFirst().at(1).value<QProcess::ExitStatus>(), QProcess::NormalExit);
    QVERIFY(!pty.isRunning());
    QCoreApplication::processEvents();
    QCOMPARE(finished.size(), 1);
    QCOMPARE(received, atExit);
#else
    Pty pty;
    QString program = QStringLiteral("sh");
    QStringList arguments;
    arguments << program;
    QStringList environments;
    const int result = pty.start(program, arguments, environments);

    QCOMPARE(result, 0);
    // FIXME: This often fails on multiple CIs
    // auto fpg = pty.foregroundProcessGroup();
    // auto pid = pty.processId();
    //  Actual   (fpg): 100000; Expected (pid): 28534
    //  Actual   (fpg): 0; Expected (pid): 3487
    // QSKIP("This often fails on multiple CIs", SkipSingle);
    //QCOMPARE(fpg, pid);
    pty.close();
#endif
}

QTEST_GUILESS_MAIN(PtyTest)

#include "moc_PtyTest.cpp"
