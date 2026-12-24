/*
    SPDX-FileCopyrightText: 2026 Konsole for Windows contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

class QApplication;

namespace Konsole::WindowsAppearance
{
// Call after KIconTheme, KStyleManager and configuration migration, before
// constructing the first window or loading any terminal profiles.
void initialize(QApplication &app);
}
