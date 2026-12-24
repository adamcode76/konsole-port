/*
    SPDX-FileCopyrightText: 2023 Theodore Wang <theodorewang12@gmail.com>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

// Own
#include "ProcessInfoTest.h"

// Qt
#include <QDir>
#include <QString>
#include <QTest>
#ifdef Q_OS_WIN
#include <QTemporaryDir>
#endif

// Konsole
#include "../ProcessInfo.h"
#include "../session/Session.h"

// Others
#include <memory>

using namespace Konsole;

#ifdef Q_OS_WIN
namespace
{
bool childReady(KProcess &process)
{
    if (!process.canReadLine() && !process.waitForReadyRead(5000)) {
        return false;
    }
    return process.readLine().trimmed() == "ready";
}

bool startChild(KProcess &process, const QString &program = QStringLiteral(PROCESS_TEST_CHILD))
{
    process.setProgram(program);
    process.setOutputChannelMode(KProcess::SeparateChannels);
    process.start();
    return process.waitForStarted(5000) && childReady(process);
}

bool stopChild(KProcess &process)
{
    return process.write("q") == 1 && process.waitForFinished(5000) && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}
}
#endif

std::unique_ptr<ProcessInfo> ProcessInfoTest::createProcInfo(const KProcess &proc)
{
    return std::unique_ptr<ProcessInfo>(ProcessInfo::newInstance(proc.processId()));
}

void ProcessInfoTest::testProcessValidity()
{
#ifdef Q_OS_WIN
    KProcess proc;
    QVERIFY2(startChild(proc), qPrintable(proc.errorString()));
    const auto info = createProcInfo(proc);
    QVERIFY(info->isValid());
    bool ok = false;
    QCOMPARE(info->pid(&ok), proc.processId());
    QVERIFY(ok);
    QCOMPARE(info->parentPid(&ok), QCoreApplication::applicationPid());
    QVERIFY(ok);
    QVERIFY(stopChild(proc));
#else
    if (Session::checkProgram(QStringLiteral("bash")).isEmpty())
        return;

    KProcess proc;
    proc.setProgram(QStringLiteral("bash"));
    proc.start();

    QVERIFY(createProcInfo(proc)->isValid());

    proc.close();
    proc.waitForFinished(1000);
#endif
}

void ProcessInfoTest::testProcessCwd()
{
#ifdef Q_OS_WIN
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString childDir = root.filePath(QStringLiteral("Konsole cwd \u65e5\u672c"));
    QVERIFY(QDir().mkdir(childDir));
    KProcess proc;
    proc.setWorkingDirectory(childDir);
    QVERIFY2(startChild(proc), qPrintable(proc.errorString()));
    auto procInfo = createProcInfo(proc);
    QVERIFY(procInfo->isValid());
    bool ok = false;
    QCOMPARE(QDir(procInfo->currentDir(&ok)), QDir(childDir));
    QVERIFY(ok);
    QCOMPARE(proc.write("u"), 1);
    QVERIFY(childReady(proc));
    procInfo->update();
    QCOMPARE(QDir(procInfo->currentDir(&ok)), QDir(root.path()));
    QVERIFY(ok);
    QVERIFY(stopChild(proc));
#elif !defined(Q_OS_FREEBSD)
    if (Session::checkProgram(QStringLiteral("bash")).isEmpty())
        return;

    KProcess proc;
    proc.setProgram({QStringLiteral("bash"), QStringLiteral("-x")});
    proc.start();

    auto procInfo = createProcInfo(proc);
    const QString startDir(QDir::currentPath());
    const QString parentDir(startDir.mid(0, startDir.lastIndexOf(QLatin1Char('/'))));

    bool ok;
    QString currDir;

    currDir = procInfo->currentDir(&ok);
    QVERIFY(ok);
    QCOMPARE(currDir, startDir);

    proc.write(QStringLiteral("cd ..\n").toLocal8Bit());
    proc.waitForReadyRead(1000);
    procInfo->update();

    currDir = procInfo->currentDir(&ok);
    QVERIFY(ok);
    QCOMPARE(currDir, parentDir);

    proc.write(QStringLiteral("exit\n").toLocal8Bit());
    proc.waitForFinished(1000);
#endif
}

void ProcessInfoTest::testProcessNameSpecialChars()
{
#ifdef Q_OS_WIN
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QStringList names{QStringLiteral("(( a("), QStringLiteral("("), QStringLiteral("ab) ("), QStringLiteral(")"), QStringLiteral("\u65e5 \u672c")};
    for (const auto &name : names) {
        const auto program = dir.filePath(name + QStringLiteral(".exe"));
        QVERIFY(QFile::copy(QStringLiteral(PROCESS_TEST_CHILD), program));
        KProcess proc;
        QVERIFY2(startChild(proc, program), qPrintable(proc.errorString()));
        const auto info = createProcInfo(proc);
        QVERIFY(info->isValid());
        bool ok = false;
        QCOMPARE(info->name(&ok), name);
        QVERIFY(ok);
        QVERIFY(stopChild(proc));
    }
#elif !defined(Q_OS_FREEBSD)
    if (Session::checkProgram(QStringLiteral("bash")).isEmpty())
        return;

    const QVector<QString> specNames({QStringLiteral("(( a("), QStringLiteral("("), QStringLiteral("ab) ("), QStringLiteral(")")});

    KProcess mainProc;
    mainProc.setProgram({QStringLiteral("bash"), QStringLiteral("-x")});
    mainProc.start();

    auto mainProcInfo = createProcInfo(mainProc);
    bool ok;

    for (auto specName : specNames) {
        mainProc.write(QStringLiteral("cp $(which bash) '%1'\n").arg(specName).toLocal8Bit());
        mainProc.waitForReadyRead(1000);
        mainProc.write(QStringLiteral("exec %1'%2'\n").arg(QDir::currentPath() + QDir::separator(), specName).toLocal8Bit());
        mainProc.waitForReadyRead(1000);

        mainProcInfo->update();

        QDir::current().remove(specName);

        const QString currName(mainProcInfo->name(&ok));
        QVERIFY(ok);
        QCOMPARE(currName, specName);
    }

    mainProc.write(QStringLiteral("exit\n").toLocal8Bit());
    mainProc.waitForFinished(1000);
#endif
}

QTEST_MAIN(ProcessInfoTest)

#include "moc_ProcessInfoTest.cpp"
