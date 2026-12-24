/*
    SPDX-License-Identifier: GPL-2.0-or-later

    Uses the hidden display + detached session fixture pattern from KDE's
    src/autotests/TerminalDisplayAccessibleTest.cpp.
    SPDX-FileCopyrightText: 2026 Zhuxuan Huang <raycppwizard@outlook.com>
*/

#include <QApplication>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QProcessEnvironment>
#include <QScreen>
#include <QStandardPaths>
#include <QStyle>
#include <QSysInfo>
#include <QTimer>
#include <KLocalizedString>
#include "Emulation.h"
#include "Pty.h"
#include "ScreenWindow.h"
#include "history/compact/CompactHistoryType.h"
#include "profile/Profile.h"
#include "session/Session.h"
#include "session/SessionController.h"
#include "session/SessionManager.h"
#include "terminalDisplay/TerminalDisplay.h"

#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <vector>

using namespace Konsole;

namespace
{
using Samples = std::vector<double>;

double ms(const QElapsedTimer &clock)
{
    return clock.nsecsElapsed() / 1000000.0;
}

void check(bool condition, const QString &failure)
{
    if (!condition) {
        throw std::runtime_error(failure.toStdString());
    }
}

QJsonObject stats(Samples samples)
{
    check(!samples.empty(), QStringLiteral("Empty measurement"));
    std::sort(samples.begin(), samples.end());
    const auto rank = [&samples](double p) {
        return samples.at(static_cast<size_t>(std::ceil(samples.size() * p)) - 1);
    };
    return {{"count", int(samples.size())}, {"min", samples.front()}, {"p50", rank(.50)},
            {"p95", rank(.95)}, {"p99", rank(.99)}, {"max", samples.back()},
            {"mean", std::accumulate(samples.cbegin(), samples.cend(), 0.0) / samples.size()}};
}

// Sleep in Qt's dispatcher. Timed scenarios never use a busy loop.
void pump(int duration)
{
    QEventLoop loop;
    QTimer::singleShot(duration, Qt::PreciseTimer, &loop, &QEventLoop::quit);
    loop.exec();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

QString echoChild()
{
    return QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + QStringLiteral("/bench-echo.exe"));
}

double cpuMilliseconds()
{
    FILETIME created{}, terminated{}, kernel{}, user{};
    check(GetProcessTimes(GetCurrentProcess(), &created, &terminated, &kernel, &user), "GetProcessTimes failed");
    const auto total = [](FILETIME t) {
        return (quint64(t.dwHighDateTime) << 32) | t.dwLowDateTime;
    };
    return double(total(kernel) + total(user)) / 10000.;
}

QJsonObject resources()
{
    DWORD handles = 0;
    check(GetProcessHandleCount(GetCurrentProcess(), &handles), "GetProcessHandleCount failed");
    PROCESS_MEMORY_COUNTERS_EX pm{};
    pm.cb = sizeof(pm);
    check(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&pm), sizeof(pm)),
          "GetProcessMemoryInfo failed");
    int threads = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    check(snap != INVALID_HANDLE_VALUE, "CreateToolhelp32Snapshot failed");
    THREADENTRY32 thread{};
    thread.dwSize = sizeof(thread);
    if (Thread32First(snap, &thread)) {
        do {
            if (thread.th32OwnerProcessID == GetCurrentProcessId()) {
                ++threads;
            }
        } while (Thread32Next(snap, &thread));
    }
    CloseHandle(snap);
    check(threads > 0, "No threads enumerated");
    return {{"handles", int(handles)}, {"threads", threads},
            {"gdi", int(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS))},
            {"userObjects", int(GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS))},
            {"privateBytes", qint64(pm.PrivateUsage)}, {"workingSetBytes", qint64(pm.WorkingSetSize)}};
}

struct Fixture {
    TerminalDisplay display;
    Session session;
    std::unique_ptr<SessionController> controller;
    Emulation *em = session.emulation();
    QImage image;
    QString font;

    Fixture()
    {
        QObject::disconnect(em, &Emulation::imageSizeInitialized, &session, &Session::run);
        auto profile = Profile::Ptr(new Profile);
        profile->useBuiltin();
        profile->setProperty(Profile::ShowTerminalSizeHint, false);
        profile->setProperty(Profile::HistorySize, 10000);
        if (QFontDatabase::families().contains(QStringLiteral("Hack"))) {
            profile->setProperty(Profile::Font, QFont(QStringLiteral("Hack"), 10));
        }
        font = QFontInfo(profile->font()).family();
        SessionManager::instance()->setSessionProfile(&session, profile);
        controller = std::make_unique<SessionController>(&session, &display, nullptr);
        display.applyProfile(profile);
        display.setAttribute(Qt::WA_DontShowOnScreen);
        display.setSize(110, 28);
        display.resize(display.sizeHint());
        session.addView(&display);
        display.show();
        QCoreApplication::processEvents();
        em->setImageSize(display.lines(), display.columns());
        em->setCodec(QByteArrayLiteral("UTF-8"));
        em->setHistory(CompactHistoryType(10000));
        check(display.lines() >= 20 && display.columns() >= 90, "Invalid terminal geometry");
        image = QImage(display.size() * display.devicePixelRatioF(), QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(display.devicePixelRatioF());
        image.fill(Qt::transparent);
        pump(90);
        render();
        check(!session.isRunning(), "An unexpected shell was started");
    }

    ~Fixture()
    {
        display.setScreenWindow(nullptr);
    }

    void render()
    {
        display.render(&image);
    }

    void receive(const QByteArray &bytes)
    {
        em->receiveData(bytes.constData(), int(bytes.size()));
    }

    QString visible()
    {
        return session.getAllDisplayedText(false);
    }

    void key(char c)
    {
        const unsigned vk = c - 'a' + 'A';
        const auto scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
        for (auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
            QKeyEvent event(type, int(vk), Qt::NoModifier, scan, vk, 0, QString(QChar::fromLatin1(c)));
            QApplication::sendEvent(&display, &event);
        }
    }

    // The signal is connected after TerminalDisplay::updateImage. Capture its
    // timestamp first, then verify series-specific text so a stale event cannot pass.
    template<typename Func>
    double untilText(const QString &expected, Func trigger, int timeout = 3000)
    {
        QEventLoop loop;
        QTimer guard;
        guard.setSingleShot(true);
        QObject::connect(&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
        double latency = -1;
        QElapsedTimer clock;
        QObject::connect(em, &Emulation::outputChanged, &loop, [&] {
            const auto elapsed = ms(clock);
            if (latency < 0 && visible().contains(expected)) {
                latency = elapsed;
                loop.quit();
            }
        });
        guard.start(timeout);
        clock.start();
        trigger();
        if (latency < 0) {
            loop.exec();
        }
        check(latency >= 0, QStringLiteral("No display update for %1 after %2 ms").arg(expected).arg(timeout));
        return latency;
    }
};

QJsonObject directLatency(Fixture &term, int runs)
{
    Samples times;
    for (int i = 0; i < runs + 3; ++i) {
        const auto expected = QStringLiteral("direct-%1").arg(i, 4, 10, QLatin1Char('0'));
        const auto payload = expected.toUtf8() + "\r\n";
        auto elapsed = term.untilText(expected, [&] { term.receive(payload); });
        if (i >= 3) {
            times.push_back(elapsed);
        }
        // Isolated writes simulate typed lines rather than continuous output.
        pump(20);
    }
    return stats(times);
}

QJsonObject echoLatency(Fixture &term, int runs)
{
    term.session.setProgram(echoChild());
    term.session.setArguments({echoChild()});
    term.session.setInitialWorkingDirectory(QCoreApplication::applicationDirPath());
    term.session.setAutoClose(true);
    bool finished = false;
    QEventLoop finishedLoop;
    QObject::connect(&term.session, &Session::finished, &finishedLoop, [&](Session *) {
        finished = true;
        finishedLoop.quit();
    });
    const auto ready = term.untilText("KB-READY", [&] { term.session.run(); }, 6000);
    const bool packagedConpty = GetModuleHandleW(L"conpty.dll") != nullptr;
    Samples times;
    for (int i = 1; i <= runs + 3; ++i) {
        const char key = (i % 2) ? 'a' : 'b';
        const auto expected = QStringLiteral("KB-%1-%2").arg(i, 4, 10, QLatin1Char('0')).arg(QChar::fromLatin1(key));
        auto elapsed = term.untilText(expected, [&] { term.key(key); });
        if (i > 3) {
            times.push_back(elapsed);
        }
        pump(20);
    }
    term.key('z');
    if (!finished) {
        QTimer::singleShot(5000, &finishedLoop, &QEventLoop::quit);
        finishedLoop.exec();
    }
    check(finished, "Echo child failed to finish");
    pump(80);
    return {{"childReadyMs", ready}, {"keyToModelMs", stats(times)}, {"lastLineDelivered", term.visible().contains("KB-DONE")},
            {"conptyDllLoaded", packagedConpty}};
}

QJsonObject synchronizedUpdates(Fixture &term)
{
    pump(90);
    int notifications = 0;
    QObject guard;
    QObject::connect(term.em, &Emulation::outputChanged, &guard, [&] { ++notifications; });
    term.receive("\x1b[?2026h");
    notifications = 0;
    for (int i = 0; i < 6; ++i) {
        term.receive("sync-piece\r\n");
        pump(20);
    }
    const int during = notifications;
    const double released = term.untilText("sync-end", [&] {
        term.receive("sync-end\r\n\x1b[?2026l");
    });
    const int end = notifications - during;
    check(during == 0 && end == 1, "DECSET 2026 published an incomplete update or lost the final update");
    term.receive("\x1b[?2026h");
    const auto timeout = term.untilText("watchdog", [&] { term.receive("watchdog\r\n"); }, 3000);
    term.receive("\x1b[?2026l");
    check(timeout >= 750 && timeout <= 2500, "DECSET 2026 watchdog was outside the expected interval");
    return {{"intermediateUpdates", during}, {"releaseUpdates", end}, {"releaseMs", released}, {"watchdogMs", timeout}};
}

QJsonObject streaming(Fixture &term, int duration)
{
    pump(90);
    Samples intervals;
    Samples dispatch;
    QTimer source;
    source.setTimerType(Qt::PreciseTimer);
    source.setInterval(1);
    QElapsedTimer clock;
    double previous = 0;
    double previousWrite = 0;
    int writes = 0;
    int updates = 0;
    const QByteArray payload("\x1b[38;2;61;174;233mKDE \x1b[0mstream: 0123456789 abcdefghijklmnopqrstuvwxyz\r\n");
    auto connection = QObject::connect(term.em, &Emulation::outputChanged, &source, [&] {
        const auto now = ms(clock);
        if (updates++) {
            intervals.push_back(now - previous);
        }
        previous = now;
    });
    QObject::connect(&source, &QTimer::timeout, &source, [&] {
        const auto now = ms(clock);
        if (writes++) {
            dispatch.push_back(now - previousWrite);
        }
        previousWrite = now;
        term.receive(payload);
    });
    const auto cpuStart = cpuMilliseconds();
    clock.start();
    source.start();
    pump(duration);
    source.stop();
    const auto elapsed = ms(clock);
    const auto cpu = cpuMilliseconds() - cpuStart;
    QObject::disconnect(connection);
    pump(90);
    check(writes > 5 && updates > 3, "Insufficient streaming samples");
    return {{"sourceTimerMs", 1}, {"sourceWrites", writes}, {"wallMs", elapsed},
            {"processCpuMs", cpu}, {"notifications", updates}, {"notificationsPerSecond", 1000.0 * updates / elapsed},
            {"notificationGapMs", stats(intervals)}, {"sourceDispatchGapMs", stats(dispatch)}};
}

QJsonObject throughput(Fixture &term, int lines)
{
    // Every row is shorter than the viewport. Include multibyte Unicode, SGR
    // and a per-row marker so scrolling cannot be optimized away as unchanged.
    std::vector<QByteArray> blocks;
    int bytes = 0;
    for (int i = 0; i < lines; ++i) {
        if (!(i % 128)) {
            blocks.emplace_back();
        }
        blocks.back() += "\x1b[38;2;61;174;233mline ";
        blocks.back() += QByteArray::number(i).rightJustified(6, '0');
        blocks.back() += "\x1b[0m  \xe2\x9c\x93  A quick brown fox jumps over the lazy dog 0123456789\r\n";
    }
    for (const auto &block : blocks) {
        bytes += int(block.size());
    }
    QElapsedTimer clock;
    clock.start();
    for (const auto &block : blocks) {
        term.receive(block);
    }
    const auto elapsed = ms(clock);
    pump(100);
    const QString last = QStringLiteral("line %1").arg(lines - 1, 6, 10, QLatin1Char('0'));
    check(term.visible().contains(last), "End of scrollback stream lost");
    const int retained = term.display.screenWindow()->screen()->getHistLines();
    check(retained >= 9000 && retained <= 10500, "Unexpected history size after sustained output");
    return {{"bytes", bytes}, {"lines", lines}, {"elapsedMs", elapsed}, {"retainedHistoryLines", retained},
            {"MiBPerSecond", bytes * 1000. / (1048576. * elapsed)}, {"linesPerSecond", lines * 1000. / elapsed}};
}

QJsonObject scrollPaint(Fixture &term, int steps)
{
    auto window = term.display.screenWindow();
    const int startLine = window->currentLine();
    const auto startText = term.visible();
    check(window->atEndOfOutput(), "Screen window did not track output");
    term.render();
    const auto startImage = term.image.copy();
    Samples movement;
    Samples paint;
    Samples combined;
    QElapsedTimer clock;
    for (int i = 0; i < steps * 2; ++i) {
        const int delta = i < steps ? -3 : 3;
        const int line = window->currentLine();
        clock.start();
        term.display.scrollScreenWindow(ScreenWindow::ScrollLines, delta);
        const auto moved = ms(clock);
        term.render();
        const auto rendered = ms(clock);
        movement.push_back(moved);
        paint.push_back(rendered - moved);
        combined.push_back(rendered);
        check(window->currentLine() == line + delta, "Scrollback movement skipped a row");
        if (i == steps - 1) {
            check(startImage != term.image && startText != term.visible(), "Rendered viewport did not change after scrolling");
        }
        if (!(i % 12)) {
            QCoreApplication::processEvents();
        }
    }
    check(window->currentLine() == startLine && window->atEndOfOutput() && term.visible() == startText,
          "Round trip through the scrollback did not restore the viewport");
    return {{"frames", steps * 2}, {"linesPerStep", 3}, {"modelStepMs", stats(movement)},
            {"fullViewportRenderMs", stats(paint)}, {"combinedMs", stats(combined)}, {"restored", true}};
}

struct CycleResult {
    bool explicitClose = false;
    int completions = 0;
    bool sawFinalLine = false;
    double readyMs = -1;
    double closeMs = -1;
};

CycleResult cycle(bool explicitClose)
{
    CycleResult result;
    result.explicitClose = explicitClose;
    Pty pty;
    QEventLoop ready;
    QEventLoop finished;
    QObject scope;
    QByteArray output;
    QObject::connect(&pty, &Pty::receivedData, &scope, [&](const char *data, int length) {
        output.append(data, length);
        if (output.contains("KB-READY")) {
            ready.quit();
        }
    });
    QObject::connect(&pty, &Pty::finished, &scope, [&](int, QProcess::ExitStatus) {
        ++result.completions;
        finished.quit();
    });
    QElapsedTimer timer;
    timer.start();
    const auto status = pty.start(echoChild(), {}, QCoreApplication::applicationDirPath(),
                                  QProcessEnvironment::systemEnvironment().toStringList(), 110, 28);
    check(status == 0, QStringLiteral("Pty::start failed: %1").arg(pty.errorString()));
    QTimer::singleShot(5000, &ready, &QEventLoop::quit);
    if (!output.contains("KB-READY")) {
        ready.exec();
    }
    result.readyMs = ms(timer);
    check(output.contains("KB-READY"), "Lifecycle child did not become ready");
    const int pid = pty.shellProcessId();
    check(pid > 0, "Lifecycle child had no PID");
    HANDLE child = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    check(child != nullptr, "Could not observe own echo child");
    pty.setWindowSize(120, 34, 1100, 600);
    pty.setWindowSize(110, 28, 1024, 520);
    timer.restart();
    if (explicitClose) {
        pty.closePty();
    } else {
        pty.sendData("z");
        QTimer::singleShot(5000, &finished, &QEventLoop::quit);
        if (!result.completions) {
            finished.exec();
        }
    }
    // An explicit close may return before its worker thread has reaped the
    // console. Poll the private child handle, servicing Qt between attempts.
    while (WaitForSingleObject(child, 0) == WAIT_TIMEOUT && timer.elapsed() < 5000) {
        pump(5);
    }
    const bool closed = WaitForSingleObject(child, 0) == WAIT_OBJECT_0;
    CloseHandle(child);
    result.closeMs = ms(timer);
    pump(25);
    result.sawFinalLine = output.contains("KB-DONE");
    check(closed, "Echo process survived PTY teardown");
    check(explicitClose || result.completions > 0, "Natural completion was never signalled");
    return result;
}

QJsonObject lifecycle(int count)
{
    for (int i = 0; i < 4; ++i) {
        cycle(i % 2);
    }
    pump(200);
    const auto before = resources();
    QJsonArray snapshots;
    Samples ready;
    Samples natural;
    Samples closes;
    int extraSignals = 0;
    int explicitSignals = 0;
    int finalLines = 0;
    for (int i = 0; i < count; ++i) {
        auto sample = cycle(i % 2);
        ready.push_back(sample.readyMs);
        extraSignals += std::max(0, sample.completions - 1);
        if (sample.explicitClose) {
            closes.push_back(sample.closeMs);
            explicitSignals += int(sample.completions > 0);
        } else {
            natural.push_back(sample.closeMs);
            finalLines += int(sample.sawFinalLine);
        }
        pump(20);
        if ((i + 1) % 4 == 0) {
            snapshots.append(resources());
        }
    }
    pump(350);
    const auto after = resources();
    QJsonObject delta;
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        delta[it.key()] = after[it.key()].toInteger() - it.value().toInteger();
    }
    return {{"cycles", count}, {"warmupCycles", 4}, {"before", before}, {"after", after}, {"delta", delta},
            {"childReadyMs", stats(ready)}, {"naturalExitMs", stats(natural)}, {"explicitCloseMs", stats(closes)},
            {"duplicateCompletionSignals", extraSignals}, {"explicitCompletionSignals", explicitSignals},
            {"expectedFinalLines", int(natural.size())}, {"receivedFinalLines", finalLines}, {"everyFourthCycle", snapshots}};
}
} // namespace

int main(int argc, char **argv)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    app.setApplicationName(QStringLiteral("konsole-bench"));
    KLocalizedString::setApplicationDomain("konsole");
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({"out", "Write the measured report to this JSON file.", "file"});
    parser.addOption({"quick", "Run a smaller diagnostic sample."});
    parser.addOption({"skip-pty", "Measure only the model and rendering paths."});
    parser.addOption({"only", "Run one scenario by name.", "scenario"});
    parser.addOption({"label", "Record the tested build label.", "name", "unknown"});
    parser.process(app);
    const bool quick = parser.isSet("quick");
    const bool pty = !parser.isSet("skip-pty");
    const auto only = parser.value("only");
    const auto enabled = [&only](const QString &test) { return only.isEmpty() || only == test; };
    QJsonObject report{{"tool", "konsole-bench"}, {"schema", 1}, {"label", parser.value("label")},
                       {"utc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                       {"qt", qVersion()}, {"os", QSysInfo::prettyProductName()}, {"kernel", QSysInfo::kernelVersion()},
                       {"platform", app.platformName()}, {"quick", quick}, {"style", app.style()->objectName()},
                       {"primaryHz", app.primaryScreen()->refreshRate()}};
    QJsonObject results;
    bool failed = false;
    auto write = [&] {
        report["tests"] = results;
        const auto body = QJsonDocument(report).toJson();
        if (parser.isSet("out")) {
            QFile file(parser.value("out"));
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(body) != body.size()) {
                std::fprintf(stderr, "Cannot save %s\n", qPrintable(file.fileName()));
                failed = true;
            }
        }
    };
    auto run = [&](const QString &name, auto test) {
        std::fprintf(stderr, "Running %s\n", qPrintable(name));
        std::fflush(stderr);
        report["active"] = name;
        write();
        try {
            results[name] = test();
        } catch (const std::exception &e) {
            std::fprintf(stderr, "FAILED %s: %s\n", qPrintable(name), e.what());
            results[name] = QJsonObject{{"error", QString::fromUtf8(e.what())}};
            failed = true;
        }
        report.remove("active");
        write();
    };
    const QDir fonts(QCoreApplication::applicationDirPath() + "/data/fonts");
    for (const QString &file : fonts.entryList({"*.ttf"}, QDir::Files)) {
        QFontDatabase::addApplicationFont(fonts.filePath(file));
    }
    if (only != "lifecycle") {
        try {
            Fixture term;
            report["geometry"] = QJsonObject{{"columns", term.display.columns()}, {"rows", term.display.lines()},
                {"pixelsX", term.image.width()}, {"pixelsY", term.image.height()}, {"dpr", term.image.devicePixelRatio()},
                {"terminalFont", term.font}, {"screenHz", term.display.screen()->refreshRate()}};
            if (enabled("directLatency")) {
                run("directLatency", [&] { return directLatency(term, quick ? 8 : 50); });
            }
            if (enabled("synchronizedUpdates")) {
                run("synchronizedUpdates", [&] { return synchronizedUpdates(term); });
            }
            if (enabled("streaming")) {
                run("streaming", [&] { return streaming(term, quick ? 600 : 2500); });
            }
            if (enabled("backgroundStreaming")) {
                term.display.hide();
                run("backgroundStreaming", [&] { return streaming(term, quick ? 420 : 1200); });
                term.display.show();
                pump(90);
            }
            if (enabled("throughput") || enabled("scrollPaint")) {
                run("throughput", [&] { return throughput(term, quick ? 12288 : 32768); });
            }
            if (enabled("scrollPaint")) {
                run("scrollPaint", [&] { return scrollPaint(term, quick ? 12 : 120); });
            }
            if (pty && enabled("echoLatency")) {
                run("echoLatency", [&] { return echoLatency(term, quick ? 8 : 50); });
            }
        } catch (const std::exception &e) {
            report["fixtureError"] = QString::fromUtf8(e.what());
            failed = true;
        }
    }
    if (pty && enabled("lifecycle")) {
        run("lifecycle", [&] { return lifecycle(quick ? 4 : 24); });
    }
    failed = failed || results.isEmpty();
    report["completed"] = !failed;
    write();
    const auto output = QJsonDocument(report).toJson();
    std::fwrite(output.constData(), 1, size_t(output.size()), stdout);
    return failed ? 1 : 0;
}
