# SPDX-License-Identifier: GPL-2.0-or-later
"""Runs as the child in one dedicated terminal. Never attach to other consoles."""
from __future__ import annotations

import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import traceback

import win32console


def visible_text() -> str:
    """Read the *child's own* Win32 screen buffer, without redirecting its streams."""
    handle = win32console.GetStdHandle(win32console.STD_OUTPUT_HANDLE)
    info = handle.GetConsoleScreenBufferInfo()
    region = info["Window"]
    width = region.Right - region.Left + 1
    return "\n".join(
        handle.ReadConsoleOutputCharacter(width, win32console.PyCOORDType(region.Left, y)).rstrip()
        for y in range(region.Top, region.Bottom + 1)
    ).strip()


def run_target(program: str, arguments: list[str], case: str) -> dict:
    # Only fixed flags or arguments built by our local SSH fixture reach here.
    if case in ("codex", "claude") and program.lower().endswith((".cmd", ".bat")):
        if arguments not in (["--version"], ["--help"]):
            raise ValueError("Only --version or --help may be passed to a batch launcher")
        command = f'"{os.environ["COMSPEC"]}" /D /S /C ""{program}" {arguments[0]}"'
    else:
        command = [program, *arguments]
    started = time.perf_counter()
    try:
        completed = subprocess.run(command, timeout=22, check=False)
        result = {"exit": completed.returncode}
    except subprocess.TimeoutExpired:
        result = {"exit": None, "timed_out": True}
    result["ms"] = round(1000 * (time.perf_counter() - started))
    # Child commands use the live TTY. Capturing stdout with a Python PIPE would
    # accidentally test a noninteractive code path instead.
    result["lines"] = [s for s in visible_text().splitlines() if s.strip()][-8:]
    return result


def main(proof: dict) -> None:
    case = sys.argv[1]
    proof.update(
        case=case,
        pid=os.getpid(),
        cwd=os.getcwd(),
        argv=sys.argv[2:],
        marker=os.environ.get("KONSOLE_TEST_MARKER"),
        term=os.environ.get("TERM"),
        session_id_present=bool(re.fullmatch("[0-9a-fA-F]{32}", os.environ.get("SHELL_SESSION_ID", ""))),
        tty=[os.isatty(i) for i in range(3)],
    )
    proof["console_modes"] = [
        win32console.GetStdHandle(stream).GetConsoleMode()
        for stream in (win32console.STD_INPUT_HANDLE, win32console.STD_OUTPUT_HANDLE, win32console.STD_ERROR_HANDLE)
    ]
    proof["size"] = list(os.get_terminal_size())
    proof["initial_output"] = visible_text().splitlines()[-4:]
    if case in ("codex", "claude", "opencode"):
        proof["version"] = run_target(os.environ["KONSOLE_TEST_TARGET"], ["--version"], case)
        proof["help"] = run_target(os.environ["KONSOLE_TEST_TARGET"], ["--help"], case)
    elif case == "ssh":
        proof["ssh"] = run_target(os.environ["KONSOLE_TEST_TARGET"], sys.argv[2:], case)
    print("Konsole terminal probe  ✓  café  東京", flush=True)
    proof["finished"] = True


if __name__ == "__main__":
    proof: dict = {}
    try:
        main(proof)
    except Exception:
        proof["error"] = traceback.format_exc()
    path = Path(os.environ["KONSOLE_TEST_PROOF"])
    partial = path.with_suffix(".part")
    partial.write_text(json.dumps(proof, indent=2, ensure_ascii=False), encoding="utf-8")
    partial.replace(path)
    # Returning normally gives Konsole's ordinary auto-close handling a chance
    # to complete even when the assertion recorded in the JSON failed.
