/*
    SPDX-FileCopyrightText: 2026 Konsole for Windows contributors
    SPDX-License-Identifier: MIT
*/

// A real console client. Every test runs inside the pseudoconsole.
#include <windows.h>

#include <array>
#include <cwchar>
#include <string>

namespace
{
const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
HANDLE interrupted;

void print(const wchar_t *text)
{
    DWORD written = 0;
    WriteConsoleW(output, text, DWORD(std::wcslen(text)), &written, nullptr);
}

std::wstring variable(const wchar_t *name)
{
    std::wstring value(32768, L'\0');
    value.resize(GetEnvironmentVariableW(name, value.data(), DWORD(value.size())));
    return value;
}

BOOL WINAPI handleCtrl(DWORD signal)
{
    if (signal == CTRL_C_EVENT) {
        SetEvent(interrupted);
        return TRUE;
    }
    return FALSE;
}

int verifyArguments(int argc, wchar_t **argv)
{
    if (argc != 7 || std::wstring(argv[2]) != L"two words" || *argv[3] || std::wstring(argv[4]) != L"x\\\"y" || std::wstring(argv[5]) != L"end slash\\"
        || std::wstring(argv[6]) != L"\u5317\u4eac-\u00e9") {
        return 10;
    }
    wchar_t directory[32768]{};
    GetCurrentDirectoryW(DWORD(std::size(directory)), directory);
    if (variable(L"KONSOLE_TEST_CWD") != directory) {
        return 11;
    }
    if (variable(L"KONSOLE_TEST_KEY") != L"\u00e9=override" || variable(L"SystemRoot").empty() || variable(L"Path").empty()
        || variable(L"TERM") != L"xterm-256color" || variable(L"COLORTERM") != L"truecolor") {
        return 12;
    }
    print(L"ARGV_OK \u5317\u4eac \u00e9\r\n");
    return 17;
}

int interact()
{
    if (!SetConsoleMode(input, ENABLE_EXTENDED_FLAGS | ENABLE_VIRTUAL_TERMINAL_INPUT)) {
        return 20;
    }
    print(L"BEFORE_CLEAR\r\nACTIVE_PROMPT");
    std::array<char, 4096> bytes;
    std::string line;
    DWORD count = 0;
    while (ReadFile(input, bytes.data(), DWORD(bytes.size()), &count, nullptr)) {
        for (DWORD index = 0; index < count; ++index) {
            if (bytes[index] != '\r' && bytes[index] != '\n') {
                line += bytes[index];
                continue;
            }
            if (line == "size") {
                CONSOLE_SCREEN_BUFFER_INFO info{};
                if (!GetConsoleScreenBufferInfo(output, &info)) {
                    return 21;
                }
                const auto cols = info.srWindow.Right - info.srWindow.Left + 1;
                const auto rows = info.srWindow.Bottom - info.srWindow.Top + 1;
                const auto size = L" SIZE=" + std::to_wstring(cols) + L"x" + std::to_wstring(rows);
                print(size.c_str());
            } else if (line == "clear") {
                wchar_t text[14]{};
                DWORD read = 0;
                if (!ReadConsoleOutputCharacterW(output, text, 13, COORD{0, 0}, &read)) {
                    return 22;
                }
                if (std::wstring(text) != L"ACTIVE_PROMPT") {
                    print(L" TOP=");
                    print(text);
                    return 23;
                }
                print(L" CLEAR_OK");
            } else if (line == "ping") {
                print(L" PONG");
            } else if (line == "\xe5\x8c\x97\xe4\xba\xac-\xc3\xa9") {
                print(L" UTF8_OK");
            } else if (line == "quit") {
                print(L" FINAL_OUTPUT");
                return 0;
            }
            line.clear();
        }
    }
    return 24;
}

int paste()
{
    if (!SetConsoleMode(input, ENABLE_EXTENDED_FLAGS | ENABLE_VIRTUAL_TERMINAL_INPUT)) {
        return 30;
    }
    print(L"PASTE_READY");
    // Deliberately stall the client while the GUI queues a large paste.
    Sleep(350);
    size_t total = 0;
    std::array<char, 8192> bytes;
    DWORD count = 0;
    while (ReadFile(input, bytes.data(), DWORD(bytes.size()), &count, nullptr)) {
        for (DWORD index = 0; index < count; ++index) {
            if (bytes[index] != 'a' + int(total % 26)) {
                return 31;
            }
            ++total;
        }
        if (total == 262144) {
            print(L"PASTE_OK");
            return 0;
        }
    }
    return 32;
}
}

int wmain(int argc, wchar_t **argv)
{
    DWORD mode = 0;
    if (argc < 2 || !GetConsoleMode(input, &mode) || !GetConsoleMode(output, &mode) || !GetConsoleMode(GetStdHandle(STD_ERROR_HANDLE), &mode)) {
        return 1;
    }
    if (!SetConsoleOutputCP(CP_UTF8) || !SetConsoleCP(CP_UTF8)) {
        return 2;
    }
    const std::wstring test(argv[1]);
    if (test == L"args") {
        return verifyArguments(argc, argv);
    }
    if (test == L"interact") {
        return interact();
    }
    if (test == L"paste") {
        return paste();
    }
    if (test == L"interrupt") {
        interrupted = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!SetConsoleMode(input, ENABLE_PROCESSED_INPUT) || !SetConsoleCtrlHandler(handleCtrl, TRUE)) {
            return 40;
        }
        print(L"INTERRUPT_READY");
        if (WaitForSingleObject(interrupted, 5000) != WAIT_OBJECT_0) {
            return 41;
        }
        print(L"INTERRUPT_OK");
        return 0;
    }
    if (test == L"bulk") {
        std::wstring lines;
        for (int i = 0; i < 128; ++i) {
            lines += L"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ\r\n";
        }
        for (int batch = 0; batch < 64; ++batch) {
            print(lines.c_str());
        }
        print(L"BULK_END");
        return 0;
    }
    if (test == L"exit") {
        print(L"FINISH_NOW");
        return 19;
    }
    return 3;
}
