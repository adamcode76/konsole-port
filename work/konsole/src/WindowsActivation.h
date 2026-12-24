/*
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <QStringList>

namespace Konsole
{
class Application;

// The caller has already parsed the invocation and opted into process reuse.
// True means that the request was forwarded and the new process can exit.
bool forwardWindowsActivation(Application &application, const QStringList &arguments);
}
