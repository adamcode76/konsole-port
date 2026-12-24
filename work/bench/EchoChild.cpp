// SPDX-License-Identifier: GPL-2.0-or-later
// A deliberately small console child. Its only input is the parent test's letters.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>

static bool reply(HANDLE output, const char *message)
{
    const auto size = static_cast<DWORD>(std::strlen(message));
    DWORD written = 0;
    return WriteFile(output, message, size, &written, nullptr) && written == size;
}

int main()
{
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    // No character can be displayed by local line editing or automatic echo.
    if (!SetConsoleMode(input, ENABLE_VIRTUAL_TERMINAL_INPUT)
        || !SetConsoleMode(output, ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
        return 2;
    }
    if (!reply(output, "KB-READY\r\n")) {
        return 3;
    }
    int sequence = 0;
    char key = 0;
    DWORD count = 0;
    while (ReadFile(input, &key, 1, &count, nullptr) && count == 1) {
        if (key == 'z') {
            return reply(output, "KB-DONE\r\n") ? 0 : 4;
        }
        if (key != 'a' && key != 'b') {
            continue;
        }
        char line[40];
        std::snprintf(line, sizeof(line), "KB-%04d-%c\r\n", ++sequence, key);
        if (!reply(output, line)) {
            return 5;
        }
    }
    return 6;
}
