/*
    SPDX-FileCopyrightText: 2026 Rudraksha Gupta <guptarud@gmail.com>

    SPDX-License-Identifier: MIT
*/

// Started by ConPtyProcess::clearScreen() into a pseudo console, to do to its
// screen what Emulation::reset() does to the screen of Konsole: move the line
// with the cursor and the lines below it to the top, and clear the others.

#include <windows.h>

int main()
{
    HANDLE screen = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (screen == INVALID_HANDLE_VALUE || !GetConsoleScreenBufferInfo(screen, &info) || info.dwCursorPosition.Y < info.srWindow.Top) {
        return 1;
    }

    // Lines moved above the screen are dropped, and the freed ones are filled
    // with the current colors, without reverse video, underline and such
    const SHORT top = info.srWindow.Top;
    const SHORT line = info.dwCursorPosition.Y;
    const SMALL_RECT lines{0, top, SHORT(info.dwSize.X - 1), SHORT(info.dwSize.Y - 1)};
    CHAR_INFO blank;
    blank.Char.UnicodeChar = L' ';
    blank.Attributes = info.wAttributes & 0xff;
    if (!ScrollConsoleScreenBufferW(screen, &lines, &lines, COORD{0, SHORT(top - (line - top))}, &blank)) {
        return 1;
    }
    return SetConsoleCursorPosition(screen, COORD{info.dwCursorPosition.X, top}) ? 0 : 1;
}
