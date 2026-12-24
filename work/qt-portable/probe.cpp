// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <cstdio>

int main(int argc, char **argv)
{
    using P = QStandardPaths;
    QJsonObject result;
    result["early"] = P::writableLocation(P::GenericDataLocation);
    QCoreApplication application(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("KDE"));
    QCoreApplication::setApplicationName(QStringLiteral("konsole"));
    result["version"] = QString::fromLatin1(qVersion());
    QJsonArray locations;
    for (int index = P::DesktopLocation; index <= P::GenericStateLocation; ++index)
        locations.append(P::writableLocation(static_cast<P::StandardLocation>(index)));
    result["writable"] = locations;
    result["search"] = QJsonArray::fromStringList(P::standardLocations(P::GenericDataLocation));
    P::setTestModeEnabled(true);
    result["test"] = P::writableLocation(P::GenericConfigLocation);
    const QByteArray json = QJsonDocument(result).toJson(QJsonDocument::Compact);
    return std::fwrite(json.constData(), 1, size_t(json.size()), stdout) == size_t(json.size()) ? 0 : 1;
}
