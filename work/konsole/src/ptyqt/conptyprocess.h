/*
    SPDX-FileCopyrightText: 2019 Vitaly Petrov <v31337@gmail.com>
    SPDX-FileCopyrightText: 2026 Konsole for Windows contributors

    SPDX-License-Identifier: MIT
*/
#ifndef CONPTYPROCESS_H
#define CONPTYPROCESS_H

#include "iptyprocess.h"

#include <memory>

class ConPtyProcess final : public IPtyProcess
{
    Q_OBJECT

public:
    ConPtyProcess();
    ~ConPtyProcess() override;

    bool startProcess(const QString &shellPath,
                      const QStringList &arguments,
                      const QString &workingDir,
                      const QStringList &environment,
                      qint16 cols,
                      qint16 rows) override;
    bool resize(qint16 cols, qint16 rows) override;
    void clearScreen() override;
    void close() override;
    bool kill() override;
    PtyType type() override;
    QString dumpDebugInfo() override;
    QByteArray readAll() override;
    qint64 write(const QByteArray &data) override;
    bool isAvailable() override;
    int processList() const override;

private:
    struct Session;
    std::unique_ptr<Session> m_session;
};

#endif // CONPTYPROCESS_H
