/*
    SPDX-FileCopyrightText: 2019 Vitaly Petrov <v31337@gmail.com>
    SPDX-FileCopyrightText: 2026 Konsole for Windows contributors

    SPDX-License-Identifier: MIT
*/
#include "conptyprocess.h"
#include "windowscommandline.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QProcessEnvironment>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QThread>
#include <QWaitCondition>
#include <qt_windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <string>
#include <vector>

#ifndef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
#define PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE ProcThreadAttributeValue(22, FALSE, TRUE, FALSE)
using HPCON = void *;
#endif

namespace
{
struct CloseHandleDeleter {
    void operator()(HANDLE handle) const noexcept
    {
        CloseHandle(handle);
    }
};

using Handle = std::unique_ptr<void, CloseHandleDeleter>;

QString winError(const QString &operation, DWORD error)
{
    wchar_t message[1024]{};
    const auto code = HRESULT_FACILITY(error) == FACILITY_WIN32 ? HRESULT_CODE(error) : error;
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, message, std::size(message), nullptr);
    return QStringLiteral("%1 (0x%2): %3").arg(operation).arg(error, 8, 16, QLatin1Char('0')).arg(QString::fromWCharArray(message).trimmed());
}

// Keep all operations on an HPCON in the same implementation. The optional
// Microsoft redistributable supports clear and last-client exit notification.
struct ConsoleApi {
    HRESULT(WINAPI *create)(COORD, HANDLE, HANDLE, DWORD, HPCON *) = nullptr;
    HRESULT(WINAPI *resize)(HPCON, COORD) = nullptr;
    VOID(WINAPI *close)(HPCON) = nullptr;
    HRESULT(WINAPI *clear)(HPCON, BOOL) = nullptr;
    HRESULT(WINAPI *release)(HPCON) = nullptr;
    HMODULE library = nullptr;

    explicit ConsoleApi(bool redistributable)
    {
        if (redistributable) {
            const QString dir = QCoreApplication::applicationDirPath();
            if (dir.isEmpty() || !QFileInfo(dir + QStringLiteral("/OpenConsole.exe")).isFile()) {
                return;
            }
            const auto path = QDir::toNativeSeparators(dir + QStringLiteral("/conpty.dll")).toStdWString();
            library = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (library) {
                create = std::bit_cast<decltype(create)>(GetProcAddress(library, "ConptyCreatePseudoConsole"));
                resize = std::bit_cast<decltype(resize)>(GetProcAddress(library, "ConptyResizePseudoConsole"));
                close = std::bit_cast<decltype(close)>(GetProcAddress(library, "ConptyClosePseudoConsole"));
                clear = std::bit_cast<decltype(clear)>(GetProcAddress(library, "ConptyClearPseudoConsole"));
                release = std::bit_cast<decltype(release)>(GetProcAddress(library, "ConptyReleasePseudoConsole"));
            }
        } else if (const auto kernel = GetModuleHandleW(L"kernel32.dll")) {
            create = std::bit_cast<decltype(create)>(GetProcAddress(kernel, "CreatePseudoConsole"));
            resize = std::bit_cast<decltype(resize)>(GetProcAddress(kernel, "ResizePseudoConsole"));
            close = std::bit_cast<decltype(close)>(GetProcAddress(kernel, "ClosePseudoConsole"));
        }
    }

    ~ConsoleApi()
    {
        if (library) {
            FreeLibrary(library);
        }
    }

    bool available() const
    {
        return create && resize && close;
    }
};

const ConsoleApi *systemApi()
{
    static const ConsoleApi builtin(false);
    return builtin.available() ? &builtin : nullptr;
}

const ConsoleApi *preferredApi()
{
    static const ConsoleApi redist(true);
    return redist.available() ? &redist : systemApi();
}

std::wstring environmentBlock(const QStringList &overrides)
{
    // QProcessEnvironment uses case-insensitive keys on Windows. Merge first
    // so a profile's Path or TERM really overrides the inherited value.
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("TERM"), QStringLiteral("xterm-256color"));
    environment.insert(QStringLiteral("COLORTERM"), QStringLiteral("truecolor"));
    environment.insert(QStringLiteral("TERM_PROGRAM"), QStringLiteral("Konsole"));
    for (const auto &entry : overrides) {
        const qsizetype separator = entry.indexOf(u'=');
        if (separator > 0 && !entry.contains(QChar::Null)) {
            environment.insert(entry.left(separator), entry.mid(separator + 1));
        }
    }

    auto names = environment.keys();
    std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
        return CompareStringOrdinal(reinterpret_cast<LPCWCH>(a.utf16()), -1, reinterpret_cast<LPCWCH>(b.utf16()), -1, TRUE) == CSTR_LESS_THAN;
    });

    std::wstring block;
    for (const auto &name : names) {
        block += name.toStdWString();
        block += L'=';
        block += environment.value(name).toStdWString();
        block += L'\0';
    }
    block += L'\0';
    return block;
}

struct Command {
    QString application;
    QString commandLine;

    bool prepare(const QString &program, const QStringList &arguments, QString &error)
    {
        const auto path = QFileInfo(program).isAbsolute() ? program : QStandardPaths::findExecutable(program);
        if (path.isEmpty() || !QFileInfo(path).isFile()) {
            error = QStringLiteral("Cannot locate executable: %1").arg(program);
            return false;
        }

        application = QDir::toNativeSeparators(path);
        const auto fileName = QFileInfo(path).fileName();
        QStringList argv{application};
        argv.append(arguments);
        if (std::any_of(argv.cbegin(), argv.cend(), [](const QString &arg) { return arg.contains(QChar::Null); })) {
            error = QStringLiteral("NUL in executable or argument");
            return false;
        }

        if (fileName.endsWith(QStringLiteral(".cmd"), Qt::CaseInsensitive) || fileName.endsWith(QStringLiteral(".bat"), Qt::CaseInsensitive)) {
            // Batch files such as the npm CLI launchers require cmd.exe.
            // /s strips the outermost quote pair. Quote every token inside,
            // disable delayed expansion, and reject strings cmd would reparse.
            wchar_t systemDir[MAX_PATH]{};
            const auto length = GetSystemDirectoryW(systemDir, std::size(systemDir));
            if (length == 0 || length >= std::size(systemDir)) {
                error = winError(QStringLiteral("GetSystemDirectoryW"), GetLastError());
                return false;
            }
            application = QString::fromWCharArray(systemDir) + QStringLiteral("\\cmd.exe");
            commandLine = windowsCommandLine({application}) + QStringLiteral(" /d /v:off /s /c \"");
            for (const auto &arg : std::as_const(argv)) {
                if (arg.contains(u'"') || arg.contains(u'%') || arg.contains(u'\r') || arg.contains(u'\n')) {
                    error = QStringLiteral("Batch arguments containing quotes, percent signs or line breaks require an explicit shell command.");
                    return false;
                }
                commandLine += u'"' + arg + QStringLiteral("\" ");
            }
            commandLine.chop(1);
            commandLine += u'"';
        } else if (fileName.compare(QStringLiteral("cmd.exe"), Qt::CaseInsensitive) == 0 && arguments.size() >= 2
                   && (arguments.at(arguments.size() - 2).compare(QStringLiteral("/c"), Qt::CaseInsensitive) == 0
                       || arguments.at(arguments.size() - 2).compare(QStringLiteral("/k"), Qt::CaseInsensitive) == 0)) {
            // cmd.exe's command string is shell syntax, not a C runtime
            // argument. In particular a literal quote must not become \".
            const QString command = argv.takeLast();
            commandLine = windowsCommandLine(argv) + QStringLiteral(" \"") + command + u'"';
        } else {
            commandLine = windowsCommandLine(argv);
        }
        return true;
    }
};

// Attach only through PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE. Passing our pipe
// handles as standard handles would bypass the child's actual console.
DWORD createClient(HPCON console, const Command &command, const QString &directory, wchar_t *environment, PROCESS_INFORMATION &process)
{
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    if (!size) {
        return GetLastError();
    }
    std::vector<unsigned char> storage(size);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    // Null standard handles deliberately suppress inherited redirection
    // when Konsole itself was launched by another terminal or a test runner.
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size)) {
        return GetLastError();
    }
    const auto cleanup = qScopeGuard([&startup] {
        DeleteProcThreadAttributeList(startup.lpAttributeList);
    });
    if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, console, sizeof(console), nullptr, nullptr)) {
        return GetLastError();
    }

    const auto app = command.application.toStdWString();
    auto args = command.commandLine.toStdWString();
    const auto cwd = QDir::toNativeSeparators(directory).toStdWString();
    if (!CreateProcessW(app.c_str(),
                        args.data(),
                        nullptr,
                        nullptr,
                        FALSE,
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
                        environment,
                        cwd.empty() ? nullptr : cwd.c_str(),
                        &startup.StartupInfo,
                        &process)) {
        return GetLastError();
    }
    CloseHandle(process.hThread);
    return ERROR_SUCCESS;
}
}

// A synchronous pipe must never block the GUI, another pipe, or the thread
// closing the HPCON. Each session has a blocking reader, a blocking writer,
// and an event-driven control thread. Idle tabs never poll.
struct ConPtyProcess::Session {
    explicit Session(ConPtyProcess *process)
        : owner(process)
    {
    }

    ~Session()
    {
        if (controller) {
            requestClose(true);
            controller->wait();
        }
        if (console) {
            // Setup failed before the reader started. Closing our output end
            // first avoids a wait for unconsumed output on older Windows.
            output.reset();
            api->close(console);
        }
    }

    bool open(const Command &command, const QString &cwd, const QStringList &overrides, COORD size)
    {
        api = preferredApi();
        if (!api) {
            owner->m_lastError = QStringLiteral("The Windows pseudoconsole API is unavailable.");
            return false;
        }
        stop.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!stop) {
            return fail(QStringLiteral("CreateEventW(stop)"), GetLastError());
        }
        controlReady.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
        if (!controlReady) {
            return fail(QStringLiteral("CreateEventW(control)"), GetLastError());
        }

        HANDLE readEnd = nullptr;
        HANDLE writeEnd = nullptr;
        if (!CreatePipe(&readEnd, &writeEnd, nullptr, 65536)) {
            return fail(QStringLiteral("CreatePipe(input)"), GetLastError());
        }
        Handle consoleInput(readEnd);
        input.reset(writeEnd);
        if (!CreatePipe(&readEnd, &writeEnd, nullptr, 65536)) {
            return fail(QStringLiteral("CreatePipe(output)"), GetLastError());
        }
        Handle consoleOutput(writeEnd);
        output.reset(readEnd);

        HRESULT result = api->create(size, consoleInput.get(), consoleOutput.get(), 0, &console);
        if (FAILED(result) && api->library && systemApi()) {
            api = systemApi();
            result = api->create(size, consoleInput.get(), consoleOutput.get(), 0, &console);
        }
        if (FAILED(result)) {
            return fail(QStringLiteral("CreatePseudoConsole"), result);
        }

        auto environment = environmentBlock(overrides);
        PROCESS_INFORMATION process{};
        const DWORD error = createClient(console, command, cwd, environment.data(), process);
        if (error != ERROR_SUCCESS) {
            return fail(QStringLiteral("CreateProcessW"), error);
        }
        child.reset(process.hProcess);
        owner->m_pid = process.dwProcessId;

        // With the redistributable the last client disconnect closes the
        // output pipe naturally, including when a launcher exited first.
        // The inbox fallback keeps the reference so the clear helper can attach.
        released = api->clear && api->release && SUCCEEDED(api->release(console));
        return true;
    }

    bool fail(const QString &operation, DWORD error)
    {
        owner->m_lastError = winError(operation, error);
        return false;
    }

    void start()
    {
        reader.reset(QThread::create([this] {
            readLoop();
        }));
        writer.reset(QThread::create([this] {
            writeLoop();
        }));
        controller.reset(QThread::create([this] {
            controlLoop();
        }));
        reader->setObjectName(QStringLiteral("ConPTY output"));
        writer->setObjectName(QStringLiteral("ConPTY input"));
        controller->setObjectName(QStringLiteral("ConPTY control"));
        QObject::connect(controller.get(), &QThread::finished, owner, [this] {
            // All readyRead events precede this event on the Qt thread.
            auto *process = owner;
            process->m_exitCode = static_cast<int>(exitCode);
            process->m_pid = 0;
            Q_EMIT process->exited();
        }, Qt::QueuedConnection);
        reader->start();
        writer->start();
        controller->start();
    }

    void requestClose(bool discardOutput = false)
    {
        QMutexLocker lock(&mutex);
        closing = true;
        discarding |= discardOutput;
        pendingInput.clear();
        inputReady.wakeOne();
        outputConsumed.wakeOne();
        SetEvent(stop.get());
    }

    void readLoop()
    {
        // Bound the pending buffer and post exactly one event until Qt takes
        // the data. Rapid output can otherwise fill the entire event queue.
        std::array<char, 32768> buffer;
        DWORD count = 0;
        while (ReadFile(output.get(), buffer.data(), DWORD(buffer.size()), &count, nullptr) && count) {
            QMutexLocker lock(&mutex);
            while (!discarding && pendingOutput.size() + count > 65536) {
                outputConsumed.wait(&mutex);
            }
            if (!discarding) {
                const bool notify = pendingOutput.isEmpty();
                pendingOutput.append(buffer.data(), count);
                if (notify) {
                    QMetaObject::invokeMethod(owner, &IPtyProcess::readyRead, Qt::QueuedConnection);
                }
            }
        }
        SetEvent(stop.get());
    }

    void writeLoop()
    {
        for (;;) {
            QByteArray bytes;
            {
                QMutexLocker lock(&mutex);
                while (!closing && pendingInput.isEmpty()) {
                    inputReady.wait(&mutex);
                }
                if (closing) {
                    return;
                }
                pendingInput.swap(bytes);
            }

            qsizetype offset = 0;
            while (offset < bytes.size()) {
                if (WaitForSingleObject(stop.get(), 0) == WAIT_OBJECT_0) {
                    return;
                }
                const auto length = DWORD(std::min<qsizetype>(bytes.size() - offset, 32768));
                DWORD written = 0;
                if (!WriteFile(input.get(), bytes.constData() + offset, length, &written, nullptr) || !written) {
                    SetEvent(stop.get());
                    return;
                }
                offset += written;
            }
        }
    }

    void clearScreen()
    {
        if (api->clear && SUCCEEDED(api->clear(console, TRUE))) {
            return;
        }

        // Inbox Windows lacks ClearPseudoConsole. Start a short-lived client
        // in THIS console instead of changing the Qt process's attachment.
        const auto helper = QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + QStringLiteral("/konsole_conpty_clear.exe"));
        Command command{helper, windowsCommandLine({helper})};
        PROCESS_INFORMATION process{};
        const auto error = createClient(console, command, {}, nullptr, process);
        if (error == ERROR_SUCCESS) {
            Handle processHandle(process.hProcess);
            WaitForSingleObject(processHandle.get(), 1000);
        } else {
            qWarning().noquote() << winError(QStringLiteral("CreateProcessW(konsole_conpty_clear.exe)"), error);
        }
    }

    bool enqueueControl(COORD size)
    {
        QMutexLocker lock(&mutex);
        if (closing) {
            return false;
        }
        controls.push_back(size);
        return SetEvent(controlReady.get());
    }

    void controlLoop()
    {
        const HANDLE events[]{stop.get(), controlReady.get(), child.get()};
        while (WaitForMultipleObjects(released ? 2 : 3, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
            std::vector<COORD> pending;
            {
                QMutexLocker lock(&mutex);
                pending.swap(controls);
            }
            for (const auto size : pending) {
                if (WaitForSingleObject(stop.get(), 0) == WAIT_OBJECT_0) {
                    break;
                }
                if (!size.X) {
                    clearScreen();
                } else {
                    api->resize(console, size);
                }
            }
        }

        // A tab can be closed before conhost has attached its first client.
        // On the inbox implementation, retaining the input pipe during that
        // race can leave the client waiting for input forever. Signal EOF as
        // soon as the writer has relinquished its end, while still draining
        // output. Never block the Qt thread on a synchronous pipe write.
        bool requested;
        {
            QMutexLocker lock(&mutex);
            requested = closing;
        }
        requestClose();
        while (!writer->wait(50)) {
            CancelIoEx(input.get(), nullptr);
        }
        input.reset();
        // ClosePseudoConsole may block on older Windows, and it can return
        // before output is complete on 24H2+. Keep the reader alive until EOF.
        api->close(std::exchange(console, nullptr));
        if (requested && !reader->wait(1500)) {
            // A startup race must not leave an invisible shell behind.
            if (WaitForSingleObject(child.get(), 0) == WAIT_TIMEOUT) {
                TerminateProcess(child.get(), 0xc000013a);
            }
            while (!reader->wait(100)) {
                CancelIoEx(output.get(), nullptr);
            }
        } else {
            reader->wait();
        }
        output.reset();
        if (WaitForSingleObject(child.get(), 1000) == WAIT_OBJECT_0) {
            GetExitCodeProcess(child.get(), &exitCode);
        }
    }

    ConPtyProcess *const owner;
    const ConsoleApi *api = nullptr;
    HPCON console = nullptr;
    Handle child;
    Handle input;
    Handle output;
    Handle stop;
    Handle controlReady;
    bool released = false;
    DWORD exitCode = 0;

    QMutex mutex;
    QWaitCondition outputConsumed;
    QWaitCondition inputReady;
    bool closing = false;
    bool discarding = false;
    QByteArray pendingOutput;
    QByteArray pendingInput;
    std::vector<COORD> controls;

    std::unique_ptr<QThread> reader;
    std::unique_ptr<QThread> writer;
    std::unique_ptr<QThread> controller;
};

ConPtyProcess::ConPtyProcess() = default;
ConPtyProcess::~ConPtyProcess() = default;

bool ConPtyProcess::startProcess(const QString &shellPath,
                                 const QStringList &arguments,
                                 const QString &workingDir,
                                 const QStringList &environment,
                                 qint16 cols,
                                 qint16 rows)
{
    if (m_pid) {
        m_lastError = QStringLiteral("A terminal process is already running.");
        return false;
    }
    if (cols < 1 || rows < 1 || workingDir.contains(QChar::Null)) {
        m_lastError = QStringLiteral("Invalid ConPTY size or working directory.");
        return false;
    }

    m_lastError.clear();
    Command command;
    if (!command.prepare(shellPath, arguments, m_lastError)) {
        return false;
    }
    auto session = std::make_unique<Session>(this);
    if (!session->open(command, workingDir, environment, {cols, rows})) {
        return false;
    }
    m_shellPath = shellPath;
    m_exitCode = -1;
    m_size = {cols, rows};
    m_session = std::move(session);
    m_session->start();
    Q_EMIT started();
    return true;
}

bool ConPtyProcess::resize(qint16 cols, qint16 rows)
{
    if (cols <= 0 || rows <= 0 || !m_pid) {
        return false;
    }
    const std::pair size{cols, rows};
    if (m_size != size) {
        if (!m_session->enqueueControl({cols, rows})) {
            return false;
        }
        m_size = size;
    }
    return true;
}

void ConPtyProcess::clearScreen()
{
    if (m_pid) {
        m_session->enqueueControl({0, 0});
    }
}

void ConPtyProcess::close()
{
    if (m_pid) {
        m_session->requestClose();
    }
}

bool ConPtyProcess::kill()
{
    if (!m_pid) {
        return false;
    }
    TerminateProcess(m_session->child.get(), 0xc000013a); // STATUS_CONTROL_C_EXIT
    m_session->requestClose();
    return true;
}

IPtyProcess::PtyType ConPtyProcess::type()
{
    return PtyType::ConPty;
}

QString ConPtyProcess::dumpDebugInfo()
{
    return QStringLiteral("ConPTY (%1), PID: %2, columns: %3, rows: %4")
        .arg(m_session && m_session->api->library ? QStringLiteral("OpenConsole") : QStringLiteral("system"))
        .arg(m_pid)
        .arg(m_size.first)
        .arg(m_size.second);
}

QByteArray ConPtyProcess::readAll()
{
    QByteArray data;
    if (m_session) {
        QMutexLocker lock(&m_session->mutex);
        data.swap(m_session->pendingOutput);
        m_session->outputConsumed.wakeOne();
    }
    return data;
}

qint64 ConPtyProcess::write(const QByteArray &data)
{
    if (!m_pid || data.isEmpty()) {
        return 0;
    }
    QMutexLocker lock(&m_session->mutex);
    if (m_session->closing) {
        return 0;
    }
    m_session->pendingInput.append(data.constData(), data.size());
    m_session->inputReady.wakeOne();
    return data.size();
}

bool ConPtyProcess::isAvailable()
{
    return preferredApi() != nullptr;
}

int ConPtyProcess::processList() const
{
    return 0; // ProcessInfo handles foreground discovery in Konsole.
}

#include "moc_conptyprocess.cpp"
