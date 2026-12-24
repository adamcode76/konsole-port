// SPDX-License-Identifier: MIT
// A windowless, offline probe. Run only through audit.py in a disposable copy.
#include <KIO/StoredTransferJob>
#include <KIconTheme>
#include <KLocalizedString>
#include <KPluginMetaData>
#include <KProtocolInfo>
#include <KStyleManager>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QIcon>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibraryInfo>
#include <QMediaPlayer>
#include <QPluginLoader>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QSslSocket>
#include <QStandardPaths>
#include <QStyle>
#include <QTemporaryDir>
#include <QTranslator>
#include <cstdio>
#include <windows.h>
#include <tlhelp32.h>

using namespace Qt::StringLiterals;

int main(int argc, char **argv)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX | SEM_NOGPFAULTERRORBOX);
    if (!qEnvironmentVariableIsSet("KONSOLE_AUDIT_SCRATCH")) {
        return 64;
    }
    KIconTheme::initTheme();
    QApplication app(argc, argv);
    KStyleManager::initStyle();
    QJsonObject result;
    QStringList failures;
    auto check = [&](bool pass, const QString &label) {
        if (!pass) {
            failures.append(label);
        }
    };
    const QDir base(app.applicationDirPath());
    const QString root = base.absolutePath() + u'/';
    result["base"] = root;
    const auto inBundle = [=](const QString &s) {
        return s.startsWith(root, Qt::CaseInsensitive) || !s.compare(base.absolutePath(), Qt::CaseInsensitive);
    };
    for (auto path : app.libraryPaths()) {
        check(inBundle(path), u"Qt searched outside the portable copy for plugins"_s);
    }
    result["platform"] = app.platformName();
    result["style"] = app.style()->name();
    check(app.platformName() == "windows"_L1, u"Windows QPA did not load"_s);
    check(app.style()->name().contains("breeze"_L1, Qt::CaseInsensitive), u"Breeze style did not activate"_s);
    const QString translations = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
    const QString qmlPath = QLibraryInfo::path(QLibraryInfo::QmlImportsPath);
    const QString pluginPath = QLibraryInfo::path(QLibraryInfo::PluginsPath);
    check(inBundle(translations) && inBundle(qmlPath) && inBundle(pluginPath), u"Nonportable Qt paths"_s);
    for (auto file : {"Hack-Regular.ttf", "NotoSans-Regular.ttf"}) {
        QFile font(base.filePath("data/fonts/"_L1 + file));
        const int id = font.open(QIODevice::ReadOnly) ? QFontDatabase::addApplicationFontFromData(font.readAll()) : -1;
        check(id >= 0 && !QFontDatabase::applicationFontFamilies(id).isEmpty(), u"Font failed to load: "_s + file);
    }
    for (auto name : {"utilities-terminal", "tab-new", "edit-find", "document-open"}) {
        check(!QIcon::fromTheme(QString::fromLatin1(name)).pixmap(22, 22).isNull(), u"Missing icon: "_s + name);
    }
    check(QImageReader::supportedImageFormats().contains("svg"), u"SVG plugin absent"_s);
    const auto palettePath = QStandardPaths::locate(QStandardPaths::GenericDataLocation, u"color-schemes/BreezeDark.colors"_s);
    check(inBundle(palettePath), u"BreezeDark.colors is not discoverable in this copy"_s);
    KLocalizedString::setApplicationDomain("konsole");
    KLocalizedString::addDomainLocaleDir("konsole", base.filePath(QStringLiteral("data/locale")));
    KLocalizedString::setLanguages({u"de"_s});
    const QString label = i18nc("@title", "Terminal emulator");
    result["translation"] = label;
    check(label != "Terminal emulator"_L1, u"Konsole German translation did not load"_s);
    QTranslator translator;
    check(translator.load(u"qtbase_de"_s, translations), u"Qt base translation did not load"_s);
    QJsonObject versions;
    const auto plugins = KPluginMetaData::findPlugins(u"konsoleplugins"_s);
    for (auto &p : plugins) {
        const QString path = p.fileName();
        versions[p.pluginId()] = p.version();
        QPluginLoader loader(path);
        check(inBundle(path) && loader.load(), u"Cannot load plugin "_s + p.pluginId() + u" "_s + loader.errorString());
    }
    result["plugins"] = versions;
    check(versions.size() >= 2, u"Konsole plugin metadata missing"_s);
    QStringList protocols = KProtocolInfo::protocols();
    protocols.sort();
    result["protocols"] = QJsonArray::fromStringList(protocols);
    for (auto name : {"file", "http", "https", "ftp"}) {
        check(protocols.contains(QString::fromLatin1(name)), u"Missing KIO protocol: "_s + name);
    }
    if (app.arguments().contains(u"--sftp"_s)) {
        check(protocols.contains(u"sftp"_s), u"Missing KIO SFTP worker"_s);
    }
    if (protocols.contains(u"file"_s)) {
        QTemporaryDir temp(qEnvironmentVariable("KONSOLE_AUDIT_SCRATCH") + u"/job-XXXXXX"_s);
        check(temp.isValid(), u"Could not allocate local KIO scratch folder"_s);
        if (temp.isValid()) {
            const auto url = QUrl::fromLocalFile(temp.filePath(u"scrollback \u03a9.txt"_s));
            const auto contents = QByteArrayLiteral("Konsole portable KIO test\r\n");
            auto *put = KIO::storedPut(contents, url, -1, KIO::HideProgressInfo);
            put->setAutoDelete(false);
            const bool written = put->exec();
            check(written, u"KIO local write failed: "_s + put->errorString());
            delete put;
            if (written) {
                auto *get = KIO::storedGet(url, KIO::Reload, KIO::HideProgressInfo);
                get->setAutoDelete(false);
                const bool done = get->exec();
                check(done && get->data() == contents, u"KIO local file round-trip failed "_s + get->errorString() + u" "_s + QString::fromLatin1(get->data().toHex()));
                delete get;
            }
        }
    }
    check(QSslSocket::supportsSsl(), u"No SSL backend"_s);
    result["tls"] = QSslSocket::activeBackend();
    QMediaPlayer player;
    check(player.isAvailable(), u"No Qt multimedia backend"_s);
    result["media_available"] = player.isAvailable();
    // Type resolution only. Instantiating the actual download dialog would contact a server.
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData("import QtQuick\nimport org.kde.newstuff as KNS\nKNS.DialogContent {}\n", QUrl());
    check(component.isReady(), u"KNewStuff QML unavailable: "_s + component.errorString());
    result["qml_ready"] = component.isReady();
    QStringList local, outside;
    const auto win = QDir::fromNativeSeparators(qEnvironmentVariable("SystemRoot")) + u'/';
    const HANDLE process = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    if (process != INVALID_HANDLE_VALUE && Module32FirstW(process, &module)) {
        do {
            // Toolhelp's szExePath may be converted through the ANSI code page.
            wchar_t file[32768]{};
            const auto length = GetModuleFileNameW(module.hModule, file, 32768);
            check(length && length < 32768, u"Module path unavailable"_s);
            const QString path = QDir::fromNativeSeparators(QString::fromWCharArray(file, length));
            if (inBundle(path)) {
                local.append(base.relativeFilePath(path));
            } else if (!path.startsWith(win, Qt::CaseInsensitive)) {
                const auto filename = QFileInfo(path).fileName();
                outside.append(filename);
                const auto lower = path.toLower();
                check(!lower.contains("/ucrt64/"_L1) && !lower.contains("/mingw64/"_L1)
                          && !lower.contains("/msys64/"_L1) && !lower.contains("/qt6"_L1)
                          && !lower.contains("/libkf6"_L1), u"Runtime loaded outside bundle: "_s + filename);
            }
        } while (Module32NextW(process, &module));
    } else {
        failures.append(u"Module enumeration failed"_s);
    }
    if (process != INVALID_HANDLE_VALUE) {
        CloseHandle(process);
    }
    local.sort();
    outside.sort();
    result["bundle_modules"] = QJsonArray::fromStringList(local);
    result["additional_host_modules"] = QJsonArray::fromStringList(outside);
    result["failures"] = QJsonArray::fromStringList(failures);
    const auto output = QJsonDocument(result).toJson(QJsonDocument::Compact);
    std::fwrite(output.constData(), 1, output.size(), stdout);
    std::fflush(stdout);
    return failures.isEmpty() ? 0 : 1;
}
