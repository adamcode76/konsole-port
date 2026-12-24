/*
    SPDX-FileCopyrightText: 2026 Konsole for Windows contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <wchar.h>

// This optional forwarder comes last on the child PATH. Prefer a standalone
// CLI on PATH. Never execute the adjacent graphical desktop application.
static BOOL WINAPI ignoreChildInterrupt(DWORD event)
{
    return event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT;
}

int wmain(void)
{
    const WCHAR suffix[] = L"\\Programs\\@opencodedesktop\\resources\\opencode-cli.exe";
    PWSTR dir = NULL;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, KF_FLAG_DEFAULT, NULL, &dir))) {
        return 1;
    }
    size_t n = wcslen(dir) + ARRAYSIZE(suffix);
    WCHAR *program = malloc(n * sizeof(WCHAR));
    if (!program) {
        CoTaskMemFree(dir);
        return 1;
    }
    wcscpy(program, dir);
    wcscat(program, suffix);
    CoTaskMemFree(dir);

    if (GetFileAttributesW(program) == INVALID_FILE_ATTRIBUTES) {
        fputs("OpenCode CLI was not found. Install the native OpenCode CLI or OpenCode Desktop.\n", stderr);
        free(program);
        return 127;
    }

    // Replace only the executable token, retaining every quoted argument.
    const WCHAR *rest = GetCommandLineW();
    BOOL quoted = FALSE;
    for (; *rest; ++rest) {
        if (*rest == L'"') {
            quoted = !quoted;
        } else if (!quoted && (*rest == L' ' || *rest == L'\t')) {
            break;
        }
    }
    size_t size = n + 2 + wcslen(rest);
    WCHAR *args = malloc(size * sizeof(WCHAR));
    if (!args) {
        free(program);
        return 1;
    }
    swprintf(args, size, L"\"%ls\"%ls", program, rest);
    STARTUPINFOW startup = {0};
    PROCESS_INFORMATION proc = {0};
    startup.cb = sizeof(startup);
    BOOL ok = CreateProcessW(program, args, NULL, NULL, TRUE, 0, NULL, NULL, &startup, &proc);
    DWORD error = ok ? 0 : GetLastError();
    free(program);
    free(args);
    if (!ok) {
        fprintf(stderr, "OpenCode CLI launch failed (Win32 error %lu).\n", error);
        return 1;
    }
    SetConsoleCtrlHandler(ignoreChildInterrupt, TRUE);
    CloseHandle(proc.hThread);
    DWORD code = 1;
    if (WaitForSingleObject(proc.hProcess, INFINITE) == WAIT_OBJECT_0) {
        GetExitCodeProcess(proc.hProcess, &code);
    }
    CloseHandle(proc.hProcess);
    return (int)code;
}
