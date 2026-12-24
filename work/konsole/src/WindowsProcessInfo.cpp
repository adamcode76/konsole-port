/*
    SPDX-FileCopyrightText: 2026 Konsole for Windows contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "ProcessInfo.h"

#ifdef Q_OS_WIN

#include <QDir>
#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QVarLengthArray>

#include <qt_windows.h>
#include <lmcons.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winternl.h>

#include <bit>
#include <memory>

namespace
{
struct CloseNativeHandle {
    void operator()(HANDLE handle) const
    {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
    }
};
using Handle = std::unique_ptr<void, CloseNativeHandle>;

// Resolve dynamically as recommended by Microsoft. The directory is a
// best-effort fallback for shells that do not emit OSC 7. No environment
// block, stdin, or console buffers are read.
using QueryInformation = LONG(NTAPI *)(HANDLE, ULONG, PVOID, ULONG, PULONG);
const auto queryInformation = std::bit_cast<QueryInformation>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));

// The Windows SDK reserves several of these fields. Use the documented
// PROCESS_BASIC_INFORMATION layout with explicit pointer-width alignment.
struct BasicInformation {
    LONG exitStatus;
    quintptr peb;
    quintptr affinityMask;
    LONG basePriority;
    quintptr pid;
    quintptr parentPid;
};
static_assert(sizeof(BasicInformation) == sizeof(PROCESS_BASIC_INFORMATION));

template<typename Pointer>
struct NativeString {
    USHORT length;
    USHORT maximumLength;
    Pointer buffer;
};

// The same prefix of RTL_USER_PROCESS_PARAMETERS is present in both the
// native and WOW64 PEBs. Read only the requested field from this prefix.
template<typename Pointer>
struct Parameters {
    ULONG header[4];
    Pointer consoleHandle;
    ULONG consoleFlags;
    Pointer standardHandles[3];
    NativeString<Pointer> currentDirectory;
    Pointer directoryHandle;
    NativeString<Pointer> dllPath;
    NativeString<Pointer> imagePath;
    NativeString<Pointer> commandLine;
};
static_assert(offsetof(Parameters<quintptr>, commandLine) == offsetof(RTL_USER_PROCESS_PARAMETERS, CommandLine));

template<typename T>
bool readField(HANDLE process, quintptr address, T &value)
{
    SIZE_T read = 0;
    return address && ReadProcessMemory(process, reinterpret_cast<const void *>(address), &value, sizeof(value), &read) && read == sizeof(value);
}

quint64 createdAt(HANDLE process)
{
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) {
        return 0;
    }
    return (quint64(created.dwHighDateTime) << 32) | created.dwLowDateTime;
}

QString imageName(HANDLE process)
{
    QVarLengthArray<wchar_t, MAX_PATH> path(MAX_PATH);
    DWORD size = DWORD(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &size)) {
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
            return {};
        }
        path.resize(32768);
        size = DWORD(path.size());
        if (!QueryFullProcessImageNameW(process, 0, path.data(), &size)) {
            return {};
        }
    }
    QString name = QString::fromWCharArray(path.constData(), size).section(u'\\', -1).toLower();
    if (name.endsWith(QLatin1String(".exe"))) {
        name.chop(4);
    }
    return name;
}

class Client
{
public:
    bool open(DWORD pid, DWORD parentPid, quint64 parentTime)
    {
        // Validate the relationship and creation times before consulting any
        // fields of a client. The OS can reuse a PID after its owner exits.
        if (!pid || !parentPid || !parentTime || !queryInformation) {
            return false;
        }
        constexpr DWORD access = PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE;
        handle.reset(OpenProcess(access | PROCESS_VM_READ, FALSE, pid));
        if (!handle) {
            handle.reset(OpenProcess(access, FALSE, pid));
        }
        BasicInformation basic{};
        if (!handle || WaitForSingleObject(handle.get(), 0) != WAIT_TIMEOUT
            || queryInformation(handle.get(), ProcessBasicInformation, &basic, sizeof(basic), nullptr) < 0 || basic.pid != pid
            || basic.parentPid != parentPid) {
            return false;
        }
        created = createdAt(handle.get());
        if (created < parentTime) {
            return false;
        }
        peb = basic.peb;
#ifdef _WIN64
        quintptr wow64Peb = 0;
        if (queryInformation(handle.get(), ProcessWow64Information, &wow64Peb, sizeof(wow64Peb), nullptr) >= 0 && wow64Peb) {
            wow64 = true;
            peb = wow64Peb;
        }
#endif
        return true;
    }

    template<typename Pointer>
    quintptr parameters() const
    {
        // PEB.ProcessParameters follows four pointer-sized slots.
        static_assert(offsetof(PEB, ProcessParameters) == 4 * sizeof(quintptr));
        Pointer block = 0;
        return peb && readField(handle.get(), peb + 4 * sizeof(Pointer), block) ? block : 0;
    }

    template<typename Pointer>
    bool hasConsole() const
    {
        const auto address = parameters<Pointer>();
        Pointer console = 0;
        return address && readField(handle.get(), address + offsetof(Parameters<Pointer>, consoleHandle), console) && console != 0;
    }

    template<typename Pointer>
    QString field(bool commandLine) const
    {
        const auto address = parameters<Pointer>();
        const auto offset = commandLine ? offsetof(Parameters<Pointer>, commandLine) : offsetof(Parameters<Pointer>, currentDirectory);
        NativeString<Pointer> text{};
        if (!address || !readField(handle.get(), address + offset, text) || !text.buffer || !text.length || text.length > text.maximumLength
            || (text.length % sizeof(wchar_t)) != 0) {
            return {};
        }
        QString value(text.length / sizeof(wchar_t), Qt::Uninitialized);
        SIZE_T read = 0;
        if (!ReadProcessMemory(handle.get(), reinterpret_cast<const void *>(quintptr(text.buffer)), value.data(), text.length, &read) || read != text.length
            || value.contains(QChar::Null)) {
            return {};
        }
        return value;
    }

    QString field(bool commandLine) const
    {
        return wow64 ? field<quint32>(commandLine) : field<quintptr>(commandLine);
    }

    Handle handle;
    quint64 created = 0;
    quintptr peb = 0;
    bool wow64 = false;
};

struct Foreground {
    DWORD pid = 0;
    DWORD parent = 0;
    quint64 parentTime = 0;
    quint64 created = 0;
};

// Windows has no POSIX terminal foreground process group. Prefer the most
// recent console child of a shell or launcher. Stop at the actual application
// so its background workers do not take over the tab title.
Foreground foreground(DWORD shell)
{
    // Session can request the same information several times in a single
    // title update. One demand-driven snapshot serves all tabs on this thread.
    static thread_local QElapsedTimer age;
    static thread_local QMultiHash<DWORD, DWORD> children;
    static thread_local QHash<DWORD, Foreground> results;
    if (!age.isValid() || age.hasExpired(200)) {
        age.start();
        children.clear();
        results.clear();
        const Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        PROCESSENTRY32W item{};
        item.dwSize = sizeof(item);
        if (snapshot.get() != INVALID_HANDLE_VALUE && Process32FirstW(snapshot.get(), &item)) {
            do {
                children.insert(item.th32ParentProcessID, item.th32ProcessID);
            } while (Process32NextW(snapshot.get(), &item));
        }
    }
    if (const auto it = results.constFind(shell); it != results.cend()) {
        return it.value();
    }
    Client root;
    Foreground current{shell, GetCurrentProcessId(), createdAt(GetCurrentProcess()), 0};
    if (!root.open(current.pid, current.parent, current.parentTime)) {
        return {};
    }
    current.created = root.created;
    QSet<DWORD> visited;
    while (!visited.contains(current.pid) && visited.size() < 32) {
        visited.insert(current.pid);
        Foreground newest;
        QString name;
        const auto candidates = children.values(current.pid);
        for (const auto pid : candidates) {
            Client child;
            if (visited.contains(pid) || !child.open(pid, current.pid, current.created) || child.created <= newest.created
                || !(child.wow64 ? child.hasConsole<quint32>() : child.hasConsole<quintptr>())) {
                continue;
            }
            const QString candidate = imageName(child.handle.get());
            if (candidate.isEmpty() || candidate == QLatin1String("conhost") || candidate == QLatin1String("openconsole")
                || candidate == QLatin1String("ssh-agent") || candidate == QLatin1String("gpg-agent")) {
                continue;
            }
            newest = {pid, current.pid, current.created, child.created};
            name = candidate;
        }
        if (!newest.pid) {
            break;
        }
        current = newest;
        static const QSet<QString> launchers{QStringLiteral("cmd"), QStringLiteral("powershell"), QStringLiteral("pwsh"), QStringLiteral("bash"),
                                             QStringLiteral("sh"), QStringLiteral("zsh"), QStringLiteral("fish"), QStringLiteral("nu"),
                                             QStringLiteral("node"), QStringLiteral("python"), QStringLiteral("python3"), QStringLiteral("py")};
        if (!launchers.contains(name)) {
            break;
        }
    }
    results.insert(shell, current);
    return current;
}

class WindowsProcessInfo final : public Konsole::ProcessInfo
{
public:
    WindowsProcessInfo(int pid, int sessionPid)
        : ProcessInfo(pid)
        , _sessionPid(sessionPid)
    {
    }

private:
    void readProcessInfo(int pid) override
    {
        Foreground target{DWORD(pid), GetCurrentProcessId(), createdAt(GetCurrentProcess()), 0};
        if (_sessionPid > 0) {
            target = foreground(DWORD(_sessionPid));
        }
        if (pid <= 0 || DWORD(pid) != target.pid || !_client.open(target.pid, target.parent, target.parentTime)
            || (target.created && target.created != _client.created)) {
            setError(PermissionsError);
            return;
        }
        setPid(pid);
        setParentPid(int(target.parent));
        setForegroundPid(_sessionPid > 0 ? pid : foregroundProcessId(pid));
        readProcessName(pid);
        readCurrentDir(pid);
        readArguments(pid);
        readUserName();
    }

    bool readProcessName(int pid) override
    {
        if (!isValid()) {
            return false;
        }
        // An existing Windows process cannot exec() another image.
        if (_name.isEmpty()) {
            _name = imageName(_client.handle.get());
            if (_name.isEmpty()) {
                return false;
            }
            setName(_name);
        }
        if (_sessionPid <= 0) {
            setForegroundPid(foregroundProcessId(pid));
        }
        return true;
    }

    bool readCurrentDir(int) override
    {
        if (!isValid()) {
            return false;
        }
        const QString path = QDir::fromNativeSeparators(_client.field(false));
        if (path.isEmpty() || !QDir::isAbsolutePath(path)) {
            return false;
        }
        setCurrentDir(QDir::cleanPath(path));
        return true;
    }

    bool readArguments(int) override
    {
        // SSH tab titles and bookmarks are the sole consumer of argv on
        // Windows. Never inspect the arguments of unrelated applications.
        if (!isValid() || _name != QLatin1String("ssh")) {
            return false;
        }
        const QString command = _client.field(true);
        if (command.isEmpty()) {
            return false;
        }
        int count = 0;
        auto argv = CommandLineToArgvW(reinterpret_cast<const wchar_t *>(command.utf16()), &count);
        if (!argv) {
            return false;
        }
        for (int i = 0; i < count; ++i) {
            addArgument(QString::fromWCharArray(argv[i]));
        }
        LocalFree(argv);
        return true;
    }

    void readUserName() override
    {
        HANDLE rawToken = nullptr;
        if (!OpenProcessToken(_client.handle.get(), TOKEN_QUERY, &rawToken)) {
            return;
        }
        const Handle token(rawToken);
        alignas(TOKEN_USER) BYTE storage[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
        DWORD size = 0;
        if (!GetTokenInformation(token.get(), TokenUser, storage, sizeof(storage), &size)) {
            return;
        }
        PSID sid = reinterpret_cast<TOKEN_USER *>(storage)->User.Sid;
        TOKEN_ELEVATION elevation{};
        if (GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation), &size) && *GetSidSubAuthorityCount(sid)) {
            // Session uses uid == 0 for the privileged %B prompt marker.
            const DWORD rid = *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1);
            setUserId(elevation.TokenIsElevated ? 0 : int(rid));
        }
        wchar_t user[UNLEN + 1], domain[UNLEN + 1];
        DWORD userSize = UNLEN + 1, domainSize = UNLEN + 1;
        SID_NAME_USE use;
        if (LookupAccountSidW(nullptr, sid, user, &userSize, domain, &domainSize, &use)) {
            setUserName(QString::fromWCharArray(user));
        }
    }

    Client _client;
    int _sessionPid;
    QString _name;
};
}

namespace Konsole
{
int ProcessInfo::foregroundProcessId(int shellPid)
{
    if (shellPid <= 0) {
        return 0;
    }
    const auto info = foreground(DWORD(shellPid));
    return info.pid ? int(info.pid) : shellPid;
}

ProcessInfo *ProcessInfo::newWindowsInstance(int pid, int sessionPid)
{
    return new WindowsProcessInfo(pid, sessionPid);
}
}

#endif
