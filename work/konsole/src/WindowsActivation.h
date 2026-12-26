/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <QStringList>

namespace Konsole
{
class Application;
class MainWindow;
bool requestStandby(bool stop);
bool reserveStandby();
bool listenForStandby(MainWindow *window);
void prepareNextStandby();

// The caller has already parsed the invocation and opted into process reuse.
// True means that the request was forwarded and the new process can exit.
bool forwardWindowsActivation(Application &application, const QStringList &arguments);
}
