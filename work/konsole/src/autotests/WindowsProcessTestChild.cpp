/*
    SPDX-FileCopyrightText: 2026 Konsole for Windows contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

// A controllable child executable for ProcessInfoTest. No user shell or
// profile is loaded. Acknowledge each directory change before it is tested.
#include <cstdio>
#include <direct.h>

int main()
{
    for (;;) {
        std::puts("ready");
        std::fflush(stdout);
        const int command = std::getchar();
        if (command == EOF || command == 'q') {
            return 0;
        }
        if (command != 'u' || _wchdir(L"..") != 0) {
            return 1;
        }
    }
}
