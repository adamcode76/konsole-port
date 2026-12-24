# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise native Konsole sessions using only temporary homes and local commands."""
from __future__ import annotations

import argparse
from contextlib import nullcontext
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import subprocess
import sys
import time
import traceback

import win32con
import win32event
import win32job
import win32process

from loopback import Loopback

HERE = Path(__file__).resolve().parent
CASES = ("argv", "cmd", "batch", "pwsh", "bash", "ssh", "codex", "claude", "opencode")
ARGUMENTS = [
    "alpha", "", "two words", "bravo\ttab", 'quote"inside', r'before\"quote',
    "with spaces\\", "double backslash\\\\", "café — 東京 🙂", "$^!&|() % = +", "--tail",
]


def detect(args) -> dict[str, Path]:
    program_files = Path(os.environ["ProgramFiles"])
    local = Path(os.environ["LOCALAPPDATA"])
    system = Path(os.environ["SystemRoot"]) / "System32"
    result = {
        "cmd": system / "cmd.exe",
        "bash": args.bash or program_files / "Git/bin/bash.exe",
        "ssh": system / "OpenSSH/ssh.exe",
        "pwsh": args.pwsh or (args.konsole.parent / "shells/pwsh/pwsh.exe" if args.konsole else HERE.parent / "shells/pwsh/pwsh.exe"),
        "codex": args.codex or Path(shutil.which("codex.cmd") or shutil.which("codex.exe") or "codex.exe"),
        "claude": args.claude or Path(shutil.which("claude.cmd") or shutil.which("claude.exe") or "claude.exe"),
        "opencode": args.opencode or Path(shutil.which("opencode.exe") or local / "Programs/@opencodedesktop/resources/opencode-cli.exe"),
        "node": Path(shutil.which("node.exe") or program_files / "nodejs/node.exe"),
        "python": Path(sys.executable),
    }
    return {name: path.resolve() for name, path in result.items()}


def test_environment(base: Path, proof: Path, tools: dict[str, Path], case: str) -> dict[str, str]:
    home = base / "home"
    local = home / "AppData/Local"
    remote = home / "AppData/Roaming"
    temp = base / "tmp"
    # Allow-list essential Windows paths. Do not inherit API keys, proxy
    # credentials, agent sockets, startup hooks or actual user data directories.
    env = {key: os.environ[key] for key in (
        "COMSPEC", "SystemDrive", "SystemRoot", "WINDIR", "PATHEXT",
        "PROCESSOR_ARCHITECTURE", "NUMBER_OF_PROCESSORS", "ProgramFiles",
        "ProgramFiles(x86)", "ProgramW6432", "ProgramData", "CommonProgramFiles",
        "CommonProgramFiles(x86)", "CommonProgramW6432", "OS",
    ) if key in os.environ}
    env["PATH"] = os.pathsep.join(dict.fromkeys(str(d) for d in (
        tools["cmd"].parent, Path(env["SystemRoot"]), tools["ssh"].parent,
        tools["cmd"].parent / "WindowsPowerShell/v1.0",
        tools["node"].parent, tools["codex"].parent, tools["claude"].parent,
        tools["bash"].parent.parent / "cmd", tools["pwsh"].parent,
    ) if d.is_dir()))
    for key, path in {
        "USERPROFILE": home, "HOME": home, "APPDATA": remote, "LOCALAPPDATA": local,
        "TEMP": temp, "TMP": temp, "KONSOLE_PORTABLE_ROOT": base / "konsole",
        "XDG_CONFIG_HOME": home / ".config", "XDG_DATA_HOME": home / ".local/share",
        "XDG_CACHE_HOME": home / ".cache", "XDG_STATE_HOME": home / ".local/state",
        "CODEX_HOME": home / ".codex", "CLAUDE_CONFIG_DIR": home / ".claude",
        "OPENCODE_CONFIG_DIR": home / ".config/opencode", "DOTNET_CLI_HOME": home / ".dotnet",
    }.items():
        path.mkdir(exist_ok=True, parents=True)
        env[key] = str(path)
    env.update(
        HOMEDRIVE=home.drive, HOMEPATH=str(home)[len(home.drive):],
        KONSOLE_TEST_PROOF=str(proof), KONSOLE_TEST_MARKER=secrets.token_hex(12) + " — é",
        KONSOLE_TEST_TARGET=str(tools.get(case, tools["python"])),
        KONSOLE_TEST_PYTHON=str(tools["python"]), KONSOLE_TEST_PROBE=str(HERE / "probe.py"),
        PYTHONUTF8="1", PYTHONNOUSERSITE="1", PYTHONDONTWRITEBYTECODE="1",
        DISABLE_AUTOUPDATER="1", CLAUDE_CODE_DISABLE_NONESSENTIAL_TRAFFIC="1",
        DISABLE_TELEMETRY="1", OPENCODE_DISABLE_AUTOUPDATE="1", OPENCODE_DISABLE_MODELS_FETCH="1",
        OPENCODE_DISABLE_DEFAULT_PLUGINS="1", POWERSHELL_TELEMETRY_OPTOUT="1",
        POWERSHELL_UPDATECHECK="Off", DOTNET_CLI_TELEMETRY_OPTOUT="1",
        HTTP_PROXY="http://127.0.0.1:1", HTTPS_PROXY="http://127.0.0.1:1",
        ALL_PROXY="http://127.0.0.1:1", NO_PROXY="localhost,127.0.0.1",
        GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL="NUL", GIT_TERMINAL_PROMPT="0",
        LANG="en_US.UTF-8", MSYS2_ARG_CONV_EXCL="*", PAGER="cat", TERM="xterm-256color",
    )
    return env


def invocation(case: str, working: Path, tools: dict[str, Path], ssh: Loopback | None, control: bool):
    probe = [str(tools["python"]), str(HERE / "probe.py"), case]
    if case == "cmd":
        (working / "probe.cmd").write_text(
            '@echo off\nver\n"%KONSOLE_TEST_PYTHON%" "%KONSOLE_TEST_PROBE%" cmd "%CMDEXTVERSION%"\n',
            encoding="ascii",
        )
        return [str(tools["cmd"]), "/D", "/Q", "/C", "probe.cmd"]
    if case == "batch":
        script = working / "batch launcher.cmd"
        script.write_text(
            '@echo off\n"%KONSOLE_TEST_PYTHON%" "%KONSOLE_TEST_PROBE%" batch "%~1" "%~2"\n',
            encoding="ascii",
        )
        if control:
            return [str(tools["cmd"]), "/D", "/S", "/C", '""batch launcher.cmd" "two words" "é東京""']
        return [str(script), "two words", "é東京"]
    if case == "pwsh":
        script = (
            "if ([Console]::IsInputRedirected -or [Console]::IsOutputRedirected) {exit 12}; "
            "Write-Host 'PowerShell terminal'; "
            "& $env:KONSOLE_TEST_PYTHON $env:KONSOLE_TEST_PROBE pwsh $PSVersionTable.PSVersion.ToString() 'two words' 'é東京'; "
            "exit $LASTEXITCODE"
        )
        return [str(tools["pwsh"]), "-NoLogo", "-NoProfile", "-NonInteractive", "-Command", script]
    if case == "bash":
        script = (
            '[[ -t 0 && -t 1 && -t 2 ]] || exit 12; '
            'echo "Git Bash terminal"; '
            'exec "$KONSOLE_TEST_PYTHON" "$KONSOLE_TEST_PROBE" bash "$BASH_VERSION" "two words" "é東京"'
        )
        return [str(tools["bash"]), "--noprofile", "--norc", "-c", script]
    if case == "ssh":
        return probe + ssh.arguments()
    return probe + (ARGUMENTS if case == "argv" else [])


def execute(command: list[str], cwd: Path, env: dict[str, str], timeout: float, control: bool) -> dict:
    # This job contains only our newly created process and its own descendants.
    # Closing the job cannot affect any pre-existing Konsole or CLI instance.
    job = win32job.CreateJobObject(None, "")
    info = win32job.QueryInformationJobObject(job, win32job.JobObjectExtendedLimitInformation)
    info["BasicLimitInformation"]["LimitFlags"] |= win32job.JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
    win32job.SetInformationJobObject(job, win32job.JobObjectExtendedLimitInformation, info)
    startup = win32process.STARTUPINFO()
    startup.dwFlags = win32con.STARTF_USESHOWWINDOW
    startup.wShowWindow = win32con.SW_SHOWNOACTIVATE
    flags = win32con.CREATE_SUSPENDED | win32con.CREATE_UNICODE_ENVIRONMENT | win32con.CREATE_NO_WINDOW
    commandline = subprocess.list2cmdline(command)
    if control and command[1:4] == ["/D", "/S", "/C"]:
        commandline = subprocess.list2cmdline(command[:4]) + " " + command[4]
    if control:
        command = [sys.executable, str(HERE / "control.py"), command[0], commandline]
        commandline = subprocess.list2cmdline(command)
    started = time.perf_counter()
    proc, thread, pid, _ = win32process.CreateProcess(
        command[0], commandline, None, None, False, flags, env, str(cwd), startup,
    )
    try:
        try:
            win32job.AssignProcessToJobObject(job, proc)
        except Exception:
            win32process.TerminateProcess(proc, 125)
            raise
        win32process.ResumeThread(thread)
        state = win32event.WaitForSingleObject(proc, int(1000 * timeout))
        timed_out = state == win32event.WAIT_TIMEOUT
        if timed_out:
            win32job.TerminateJobObject(job, 124)
            win32event.WaitForSingleObject(proc, 3000)
        return {
            "pid": pid, "ms": round(1000 * (time.perf_counter() - started)),
            "exit": win32process.GetExitCodeProcess(proc), "timeout": timed_out,
        }
    finally:
        thread.Close()
        proc.Close()
        job.Close()


def validate(case: str, item: dict, env: dict, working: Path, control: bool) -> list[str]:
    errors = []
    parent = item["process"]
    if parent["timeout"]:
        errors.append("process did not auto-close before the deadline")
    if parent["exit"] != 0:
        errors.append(f'process exit {parent["exit"]}')
    proof = item.get("proof")
    if not proof:
        return errors + ["no child report"]
    if proof.get("error"):
        errors.append(proof["error"])
    if proof.get("case") != case or not proof.get("finished"):
        errors.append("child did not complete the expected case")
    if proof.get("marker") != env["KONSOLE_TEST_MARKER"]:
        errors.append("inherited Unicode environment marker changed")
    if Path(proof.get("cwd", "")).resolve() != working.resolve():
        errors.append("working directory changed")
    if not control and not proof.get("session_id_present"):
        errors.append("Konsole SHELL_SESSION_ID missing")
    if proof.get("tty") != [True, True, True] or len(proof.get("console_modes", [])) != 3:
        errors.append("one of stdin/stdout/stderr is not a console")
    if not all(proof.get("size", [0, 0])):
        errors.append("empty console size")
    argv = proof.get("argv", [])
    if case == "argv" and argv != ARGUMENTS:
        errors.append("Unicode / quotes / tabs / empty arguments / backslashes changed")
    elif case == "cmd" and (not argv or not argv[0].isdigit()):
        errors.append("CMD extensions missing")
    elif case == "batch" and argv != ["two words", "é東京"]:
        errors.append("batch arguments changed")
    elif case in ("pwsh", "bash"):
        prefix = r"7\.\d+\.\d+" if case == "pwsh" else r"\d+\.\d+\."
        if len(argv) != 3 or not re.match(prefix, argv[0]) or argv[1:] != ["two words", "é東京"]:
            errors.append("shell version or arguments failed")
    elif case == "ssh":
        server = item["server"]
        if server.get("peer") != "127.0.0.1" or not server.get("command_verified"):
            errors.append("loopback server did not receive the expected command")
        if not all(server.get("pty", [0, 0])):
            errors.append("OpenSSH did not request a remote PTY")
        client = proof.get("ssh", {})
        if client.get("exit") != 0 or not server.get("sent") or server["sent"] not in "\n".join(client.get("lines", [])):
            errors.append("OpenSSH banner or exit code failed")
    elif case in ("codex", "claude", "opencode"):
        for flag in ("version", "help"):
            if proof.get(flag, {}).get("exit") != 0:
                errors.append(f"{case} --{flag} failed")
        version = "\n".join(proof.get("version", {}).get("lines", []))
        pattern = {"codex": r"codex[- ]cli\s+\d+\.\d+", "claude": r"\d+\.\d+\.\d+.*Claude Code", "opencode": r"\d+\.\d+\.\d+"}
        if not re.search(pattern[case], version, re.I):
            errors.append("version text missing from live console")
        if not proof.get("help", {}).get("lines"):
            errors.append("help output missing from live console")
    return errors


def run_case(args, base: Path, case: str, tools: dict[str, Path]) -> dict:
    control = args.control
    output = base / case
    working = output / "spaces — café 東京"
    working.mkdir(parents=True)
    path = output / "proof.json"
    env = test_environment(output, path, tools, case)
    for tool in (case, "python"):
        if tool in tools and not tools[tool].is_file():
            raise FileNotFoundError(f"{tool} not available at {tools[tool]}")
    with (Loopback(working) if case == "ssh" else nullcontext()) as server:
        child = invocation(case, working, tools, server, control)
        command = child if control else [str(args.konsole), "--separate", "--workdir", str(working), "-e", *child]
        item = {"command": command, "process": execute(command, working if control else output, env, args.timeout, control)}
    if server:
        item["server"] = server.proof
    if path.is_file():
        item["proof"] = json.loads(path.read_text(encoding="utf-8"))
    item["errors"] = validate(case, item, env, working, control)
    return item


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--konsole", type=Path, help="Absolute or relative path to the native konsole.exe under test")
    mode.add_argument("--control", action="store_true", help="Validate fixtures in a headless Windows ConPTY, without Konsole")
    parser.add_argument("--case", dest="cases", action="append", choices=CASES, help="Repeat to select a subset")
    parser.add_argument("--output", type=Path, default=HERE / "runs")
    parser.add_argument("--timeout", type=float, default=35)
    for tool in ("pwsh", "bash", "codex", "claude", "opencode"):
        parser.add_argument(f"--{tool}", type=Path)
    args = parser.parse_args()
    if args.konsole:
        args.konsole = args.konsole.resolve(strict=True)
    tools = detect(args)
    mode = "control" if args.control else "konsole"
    utc = datetime.now(timezone.utc)
    base = args.output.resolve() / f"{mode}-{utc:%Y%m%d-%H%M%S}-{secrets.token_hex(2)}"
    base.mkdir(parents=True)
    report = {
        "mode": mode, "utc": utc.isoformat(), "os": sys.getwindowsversion().build,
        "tools": {k: str(v) for k, v in tools.items()}, "cases": {},
    }
    if args.konsole:
        report["sha256"] = hashlib.sha256(args.konsole.read_bytes()).hexdigest()
    print(f"Results: {base / 'report.json'}", flush=True)
    for case in args.cases or CASES:
        try:
            item = run_case(args, base, case, tools)
        except Exception:
            item = {"errors": [traceback.format_exc()]}
        report["cases"][case] = item
        errors = item["errors"]
        status = "FAIL" if errors else "PASS"
        print(f"{status} {case}: {item.get('process', {}).get('ms', '-')} ms", flush=True)
        for message in errors:
            print(message, flush=True)
        (base / "report.json").write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8")
    return int(any(item["errors"] for item in report["cases"].values()))


if __name__ == "__main__":
    raise SystemExit(main())
