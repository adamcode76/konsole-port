# SPDX-License-Identifier: GPL-2.0-or-later
"""Optional reference only. Exercise a fixture directly in a headless Windows PTY.

The actual Konsole tests never run this transport. It distinguishes problems in
test programs from problems in Konsole's implementation.
"""
from __future__ import annotations

import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import sys
import threading


class COORD(c.Structure):
    _fields_ = [("X", w.SHORT), ("Y", w.SHORT)]


class STARTUPINFOEXW(c.Structure):
    _fields_ = [
        ("cb", w.DWORD), ("lpReserved", w.LPWSTR), ("lpDesktop", w.LPWSTR), ("lpTitle", w.LPWSTR),
        ("dwX", w.DWORD), ("dwY", w.DWORD), ("dwXSize", w.DWORD), ("dwYSize", w.DWORD),
        ("dwXCountChars", w.DWORD), ("dwYCountChars", w.DWORD), ("dwFillAttribute", w.DWORD),
        ("dwFlags", w.DWORD), ("wShowWindow", w.WORD), ("cbReserved2", w.WORD),
        ("lpReserved2", w.LPVOID), ("hStdInput", w.HANDLE), ("hStdOutput", w.HANDLE),
        ("hStdError", w.HANDLE), ("lpAttributeList", w.LPVOID),
    ]


class PROCESS_INFORMATION(c.Structure):
    _fields_ = [("process", w.HANDLE), ("thread", w.HANDLE), ("pid", w.DWORD), ("tid", w.DWORD)]


k = c.WinDLL("kernel32", use_last_error=True)


def api(name, result, *args):
    call = getattr(k, name)
    call.restype, call.argtypes = result, list(args)
    return call


H, P, D = w.HANDLE, w.LPVOID, w.DWORD
pipe = api("CreatePipe", w.BOOL, P, P, P, D)
close = api("CloseHandle", w.BOOL, H)
read = api("ReadFile", w.BOOL, H, P, D, P, P)
pty_create = api("CreatePseudoConsole", w.LONG, COORD, H, H, D, P)
pty_close = api("ClosePseudoConsole", None, H)
prepare = api("InitializeProcThreadAttributeList", w.BOOL, P, D, D, P)
attach = api("UpdateProcThreadAttribute", w.BOOL, P, D, c.c_size_t, P, c.c_size_t, P, P)
release = api("DeleteProcThreadAttributeList", None, P)
create = api("CreateProcessW", w.BOOL, w.LPCWSTR, w.LPWSTR, P, P, w.BOOL, D, P, P, P, P)
wait = api("WaitForSingleObject", D, H, D)
exit_code = api("GetExitCodeProcess", w.BOOL, H, P)


def checked(value):
    if not value:
        raise c.WinError(c.get_last_error())


def drain(handle):
    buf, count = c.create_string_buffer(16384), D()
    with Path(os.environ["KONSOLE_TEST_PROOF"]).with_suffix(".vt").open("wb") as output:
        while read(handle, buf, len(buf), c.byref(count), None) and count.value:
            output.write(buf.raw[:count.value])


def main(program: str, line: str):
    server_in, writer, reader, server_out, hp = H(), H(), H(), H(), H()
    checked(pipe(c.byref(server_in), c.byref(writer), None, 0))
    checked(pipe(c.byref(reader), c.byref(server_out), None, 0))
    hr = pty_create(COORD(110, 28), server_in, server_out, 0, c.byref(hp))
    if hr < 0:
        raise OSError(f"CreatePseudoConsole failed 0x{hr & 0xFFFFFFFF:08x}")
    close(server_in)
    close(server_out)
    worker = threading.Thread(target=drain, args=(reader,), daemon=True)
    worker.start()
    si, pi, size = STARTUPINFOEXW(), PROCESS_INFORMATION(), c.c_size_t()
    prepare(None, 1, 0, c.byref(size))
    attrs = c.create_string_buffer(size.value)
    checked(prepare(attrs, 1, 0, c.byref(size)))
    try:
        checked(attach(attrs, 0, 0x00020016, hp, c.sizeof(H), None, None))
        si.cb = c.sizeof(si)
        si.lpAttributeList = c.addressof(attrs)
        checked(create(program, c.create_unicode_buffer(line), None, None, False,
                       0x00080000, None, None, c.byref(si), c.byref(pi)))
        close(pi.thread)
        if wait(pi.process, 60000) != 0:
            return 124
        code = D()
        checked(exit_code(pi.process, c.byref(code)))
        close(pi.process)
        return code.value
    finally:
        release(attrs)
        pty_close(hp)
        close(writer)
        worker.join(timeout=3)
        close(reader)


if __name__ == "__main__":
    try:
        result = main(sys.argv[1], sys.argv[2])
    except Exception:
        import traceback
        Path(os.environ["KONSOLE_TEST_PROOF"]).with_suffix(".log").write_text(traceback.format_exc(), encoding="utf-8")
        raise
    raise SystemExit(result)
