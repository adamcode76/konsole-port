/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "WindowsActivation.h"
#include "Application.h"
#include "MainWindow.h"
#include <QApplication>
#include <QProcess>
#include <QPointer>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QScopeGuard>
#include <QTimer>
#include <qt_windows.h>

namespace
{
constexpr qint64 maxPacketSize = 512 * 1024;
constexpr int startupTimeout = 2500;

// A request may contain -e. Do not cross user, logon, desktop session,
// executable, or integrity boundaries, or serve from an elevated process.
QString instanceName(HANDLE process)
{
    HANDLE token;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) {
        return {};
    }
    const auto closeToken = qScopeGuard([token]() {
        CloseHandle(token);
    });
    TOKEN_STATISTICS stats;
    DWORD session, length;
    alignas(TOKEN_MANDATORY_LABEL) BYTE label[sizeof(TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE];
    if (!GetTokenInformation(token, TokenStatistics, &stats, sizeof(stats), &length)
        || !GetTokenInformation(token, TokenSessionId, &session, sizeof(session), &length)
        || !GetTokenInformation(token, TokenIntegrityLevel, label, sizeof(label), &length)) {
        return {};
    }
    PSID integrity = reinterpret_cast<TOKEN_MANDATORY_LABEL *>(label)->Label.Sid;
    if (!IsValidSid(integrity) || *GetSidSubAuthorityCount(integrity) != 1 || *GetSidSubAuthority(integrity, 0) != SECURITY_MANDATORY_MEDIUM_RID) {
        return {};
    }
    QString path(32768, Qt::Uninitialized);
    length = path.size();
    if (!QueryFullProcessImageNameW(process, 0, reinterpret_cast<LPWSTR>(path.data()), &length)) {
        return {};
    }
    path.truncate(length);
    const auto key = QStringLiteral("%1:%2:%3:%4").arg(stats.AuthenticationId.HighPart).arg(stats.AuthenticationId.LowPart).arg(session).arg(path);
    return QStringLiteral("org.kde.konsole.") + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex());
}

bool isMatchingProcess(ULONG pid, const QString &name)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        return false;
    }
    const auto peer = instanceName(process);
    CloseHandle(process);
    return peer == name;
}

void acceptActivation(QLocalSocket *socket, Konsole::Application &application, const QString &name)
{
    ULONG pid;
    if (!GetNamedPipeClientProcessId(reinterpret_cast<HANDLE>(socket->socketDescriptor()), &pid) || !isMatchingProcess(pid, name)) {
        socket->abort();
        socket->deleteLater();
        return;
    }
    // One bounded, newline-terminated JSON array per connection. Never wait
    // for clients on the running terminal's GUI thread.
    socket->setReadBufferSize(maxPacketSize);
    QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    QTimer::singleShot(startupTimeout, socket, &QLocalSocket::abort);
    const auto readPacket = [socket, &application]() {
        if (!socket->canReadLine()) {
            if (socket->bytesAvailable() >= maxPacketSize) {
                socket->abort();
            }
            return;
        }
        const auto array = QJsonDocument::fromJson(socket->readLine(maxPacketSize)).array();
        QStringList items;
        for (const auto &value : array) {
            if (!value.isString() || value.toString().contains(QChar::Null)) {
                socket->abort();
                return;
            }
            items.append(value.toString());
        }
        if (items.isEmpty() || !QDir::isAbsolutePath(items.first())) {
            socket->abort();
            return;
        }
        const QString workingDir = items.takeFirst();
        socket->write("1", 1);
        socket->disconnectFromServer();
        application.slotActivateRequested(items, workingDir);
    };
    QObject::connect(socket, &QLocalSocket::readyRead, socket, readPacket);
    readPacket();
}

bool forwardRequest(const QString &name, QStringList arguments)
{
    QLocalSocket socket;
    socket.connectToServer(name);
    if (!socket.waitForConnected(startupTimeout)) {
        return false;
    }
    ULONG pid;
    if (!GetNamedPipeServerProcessId(reinterpret_cast<HANDLE>(socket.socketDescriptor()), &pid) || !isMatchingProcess(pid, name)) {
        return false;
    }
    AllowSetForegroundWindow(pid);
    arguments[0] = QDir::currentPath();
    const QByteArray data = QJsonDocument(QJsonArray::fromStringList(arguments)).toJson(QJsonDocument::Compact) + '\n';
    if (data.size() >= maxPacketSize || socket.write(data) != data.size()) {
        return false;
    }
    // Keep the client alive until the primary validates the peer and reads
    // the whole request. Once submitted, never retry a command automatically.
    if (!socket.bytesAvailable()) {
        socket.waitForReadyRead(startupTimeout);
    }
    if (socket.read(1) != "1") {
        qWarning("Konsole did not acknowledge the activation request.");
    }
    return true;
}
}

bool Konsole::forwardWindowsActivation(Application &application, const QStringList &arguments)
{
    const auto name = instanceName(GetCurrentProcess());
    if (name.isEmpty() || arguments.isEmpty()) {
        return false;
    }

    // Windows allows multiple listeners with the same named pipe. Elect
    // the primary with a per-session event and publish readiness atomically.
    const QString eventName = QStringLiteral("Local\\") + name;
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, reinterpret_cast<LPCWSTR>(eventName.utf16()));
    if (!ready) {
        return false;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        const auto result = WaitForSingleObject(ready, startupTimeout);
        CloseHandle(ready);
        return result == WAIT_OBJECT_0 && forwardRequest(name, arguments);
    }

    auto *server = new QLocalServer(QCoreApplication::instance());
    QObject::connect(server, &QObject::destroyed, [ready]() {
        CloseHandle(ready);
    });
    server->setSocketOptions(QLocalServer::UserAccessOption);
    QObject::connect(server, &QLocalServer::newConnection, &application, [server, &application, name]() {
        while (auto *socket = server->nextPendingConnection()) {
            acceptActivation(socket, application, name);
        }
    });
    if (!server->listen(name)) {
        delete server;
        return false;
    }
    SetEvent(ready);
    return false;
}

namespace
{
// A separate endpoint from normal single-instance command forwarding.
// This connection only accepts one operation, never text for the shell.
QString standbyName()
{
    const auto id = instanceName(GetCurrentProcess());
    const QString context = QGuiApplication::platformName() + u'|' + qEnvironmentVariable("KONSOLE_PORTABLE_ROOT") + u'|' + QDir::homePath();
    return id.isEmpty() ? QString() : id + QStringLiteral(".warm.") + QString::fromLatin1(QCryptographicHash::hash(context.toUtf8(), QCryptographicHash::Sha256).toHex());
}

HANDLE reservation = nullptr;
void releaseReservation()
{
    if (reservation) {
        CloseHandle(reservation);
        reservation = nullptr;
    }
}
}

bool Konsole::reserveStandby()
{
    const auto name = standbyName();
    if (name.isEmpty() || QDir::current() != QDir::home()) {
        return false;
    }
    const QString event = QStringLiteral("Local\\") + name;
    reservation = CreateEventW(nullptr, TRUE, FALSE, reinterpret_cast<LPCWSTR>(event.utf16()));
    if (!reservation || GetLastError() == ERROR_ALREADY_EXISTS) {
        releaseReservation();
        return false;
    }
    QObject::connect(qApp, &QObject::destroyed, &releaseReservation);
    return true;
}

bool Konsole::requestStandby(bool stop)
{
    const auto name = standbyName();
    if (name.isEmpty()) {
        return false;
    }
    const QString event = QStringLiteral("Local\\") + name;
    HANDLE ready = OpenEventW(SYNCHRONIZE, FALSE, reinterpret_cast<LPCWSTR>(event.utf16()));
    if (!ready) {
        return false;
    }
    const auto state = WaitForSingleObject(ready, stop ? startupTimeout : 0);
    CloseHandle(ready);
    if (state != WAIT_OBJECT_0) {
        return false;
    }
    QLocalSocket socket;
    socket.connectToServer(name);
    ULONG pid;
    if (!socket.waitForConnected(250)
        || !GetNamedPipeServerProcessId(reinterpret_cast<HANDLE>(socket.socketDescriptor()), &pid)
        || !isMatchingProcess(pid, instanceName(GetCurrentProcess()))) {
        return false;
    }
    if (!stop) {
        AllowSetForegroundWindow(pid);
    }
    if (socket.write(stop ? "X" : "O", 1) != 1) {
        return false;
    }
    return (socket.bytesAvailable() || socket.waitForReadyRead(750)) && socket.read(1) == "1";
}

bool Konsole::listenForStandby(MainWindow *window)
{
    auto *server = new QLocalServer(window);
    server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!reservation || !server->listen(standbyName())) {
        return false;
    }
    QObject::connect(window, &QObject::destroyed, qApp, []() {
        if (reservation) {
            QCoreApplication::quit();
        }
    });
    QObject::connect(server, &QLocalServer::newConnection, window, [server, window]() {
        while (auto *socket = server->nextPendingConnection()) {
            ULONG pid;
            if (!GetNamedPipeClientProcessId(reinterpret_cast<HANDLE>(socket->socketDescriptor()), &pid)
                || !isMatchingProcess(pid, instanceName(GetCurrentProcess()))) {
                socket->abort();
                socket->deleteLater();
                continue;
            }
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(1000, socket, &QLocalSocket::abort);
            const auto accept = [socket, server, window]() {
                if (!socket->bytesAvailable()) {
                    return;
                }
                const auto request = socket->read(1);
                if (!reservation || (request != "O" && request != "X")) {
                    socket->abort();
                    return;
                }
                releaseReservation();
                server->close();
                socket->write("1", 1);
                socket->disconnectFromServer();
                if (request == "X") {
                    QCoreApplication::quit();
                    return;
                }
                qApp->setProperty("konsoleInteractive", true);
                window->show();
                window->raise();
                window->activateWindow();
                if (qEnvironmentVariableIsSet("KONSOLE_TRACE_STARTUP")) {
                    qInfo("Konsole startup: standby activated");
                }
            };
            QObject::connect(socket, &QLocalSocket::readyRead, window, accept);
            accept();
        }
    });
    SetEvent(reservation);
    return true;
}

void Konsole::prepareNextStandby()
{
    QProcess::startDetached(QCoreApplication::applicationFilePath(), {QStringLiteral("--standby")}, QDir::homePath());
}
