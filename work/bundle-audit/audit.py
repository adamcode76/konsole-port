#!/usr/bin/env python3
"""Audit an unpacked portable Konsole bundle without using the developer's PATH.

SPDX-License-Identifier: MIT

Requires 64-bit Python 3.11+ on Windows with pefile. The optional native probe
is built by CMake. It runs in an isolated copy, never in the inspected tree.
"""

from __future__ import annotations

import argparse
import configparser
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

import pefile


AMD64 = 0x8664
DIRECTORY = pefile.DIRECTORY_ENTRY
TOKEN = re.compile(r"(api-ms-|ext-ms-)", re.I)
NOT_INBOX = re.compile(r"(vcruntime\d+|msvcp\d+|concrt\d+|lib(?:gcc|stdc\+\+|winpthread)|Qt6|[a-z]*KF6)", re.I)
FORBIDDEN = re.compile(r"(msys-2\.0|cygwin1|libcef|webview2loader|electron|wslapi)\.dll$", re.I)


def system32() -> Path:
    if sys.platform != "win32" or ctypes.sizeof(ctypes.c_void_p) != 8:
        raise RuntimeError("A 64-bit Windows Python interpreter is required")
    buf = ctypes.create_unicode_buffer(32768)
    result = ctypes.windll.kernel32.GetSystemDirectoryW(buf, len(buf))
    if not 0 < result < len(buf):
        raise ctypes.WinError()
    return Path(buf.value)


def inspect_pe(path: Path) -> dict:
    with pefile.PE(str(path), fast_load=True) as image:
        image.parse_data_directories(
            directories=[DIRECTORY["IMAGE_DIRECTORY_ENTRY_IMPORT"], DIRECTORY["IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT"]],
            import_dllnames_only=True,
        )
        def names(which):
            return sorted({entry.dll.decode("ascii").lower() for entry in getattr(image, which, ())})
        com_index = DIRECTORY["IMAGE_DIRECTORY_ENTRY_COM_DESCRIPTOR"]
        data = image.OPTIONAL_HEADER.DATA_DIRECTORY
        return {
            "machine": f"0x{image.FILE_HEADER.Machine:04x}",
            "managed": len(data) > com_index and bool(data[com_index].VirtualAddress),
            "dependencies": names("DIRECTORY_ENTRY_IMPORT"),
            "delay": names("DIRECTORY_ENTRY_DELAY_IMPORT"),
        }


def imports(bundle: Path, sdk: Path | None, report: dict):
    system = system32()
    system_names = {p.name.lower() for p in system.iterdir() if p.suffix.lower() in {".dll", ".drv"}}
    native = report["native"] = {}
    managed = report["managed"] = []
    contracts, used_system = set(), set()
    unresolved, delayed = {}, {}
    invalid, warnings = report["errors"], report["warnings"]
    # The packaged PowerShell app is a .NET host. It has a separate loader
    # scope, which must not be used to satisfy Konsole's executable imports.
    pwsh = bundle / "shells/pwsh"
    excluded = {"licenses", "sources", "source", "docs", "share"}
    for path in sorted(bundle.rglob("*")):
        if path.suffix.lower() not in (".exe", ".dll") or not path.is_file():
            continue
        rel = path.relative_to(bundle)
        if rel.parts[0].lower() in excluded:
            continue
        name = rel.as_posix()
        if FORBIDDEN.match(path.name):
            invalid.append(f"Unexpected runtime in the portable application: {name}")
        try:
            info = inspect_pe(path)
        except (pefile.PEFormatError, UnicodeError, OSError) as error:
            invalid.append(f"Unreadable PE {name}: {error}")
            continue
        if info["managed"]:
            managed.append(name)
            continue
        native[name] = info
        if info["machine"] != f"0x{AMD64:04x}":
            invalid.append(f"{name} has machine type {info['machine']}, expected x86-64")
        scope = pwsh if path.is_relative_to(pwsh) else bundle
        for key in ("dependencies", "delay"):
            for dll in info[key]:
                if FORBIDDEN.match(dll):
                    invalid.append(f"{name} imports forbidden runtime {dll}")
                if Path(dll).name != dll:
                    invalid.append(f"{name} imports path-qualified dependency {dll}")
                    continue
                if TOKEN.match(dll):
                    contracts.add(dll)
                    continue
                if (scope / dll).is_file():
                    continue
                if dll in system_names and not NOT_INBOX.match(dll):
                    used_system.add(dll)
                    continue
                if path.is_relative_to(pwsh) and (path.parent / dll).is_file():
                    continue
                table = delayed if key == "delay" else unresolved
                table.setdefault(dll, []).append(name)
    report["system_libraries"] = sorted(used_system)
    report["api_contracts"] = sorted(contracts)
    report["unresolved_imports"] = unresolved
    report["unresolved_delay_imports"] = delayed
    for dll, sources in sorted(unresolved.items()):
        in_sdk = (sdk / "bin" / dll).is_file() if sdk else False
        hint = " (available only in SDK bin)" if in_sdk else ""
        invalid.append(f"Missing {dll}{hint}, imported by {sources[0]} and {len(sources) - 1} others")
    for dll, sources in sorted(delayed.items()):
        warnings.append(f"Optional delayed dependency {dll} is absent for {', '.join(sources)}")
    if not native:
        invalid.append("No native executables or libraries found")


def layout(bundle: Path, report: dict, want_sftp: bool):
    invalid, warnings = report["errors"], report["warnings"]
    ini = configparser.ConfigParser(interpolation=None)
    ini.read(bundle / "qt.conf", encoding="utf-8-sig")
    path_config = dict(ini.items("Paths")) if ini.has_section("Paths") else {}
    report["qt_paths"] = path_config
    for key, value in path_config.items():
        if Path(value).is_absolute() or ".." in Path(value).parts:
            invalid.append(f"Nonportable qt.conf entry {key}={value}")
    prefix = Path(path_config.get("prefix", "."))
    def child(key, default):
        return (prefix / path_config.get(key, default)).as_posix()
    plugins = child("plugins", "plugins")
    qml = child("qmlimports", "qml")
    trans = child("translations", "translations")
    required = [
        "konsole.exe", "qt.conf", "*konsoleprivate*.dll", "*konsoleapp*.dll",
        "conpty.dll", "OpenConsole.exe", "shells/pwsh/pwsh.exe",
        "kioworker.exe", "kbuildsycoca6.exe", "data/fonts/Hack-Regular.ttf",
        "data/fonts/NotoSans-Regular.ttf", "data/icontheme.rcc", "data/icons/breeze/breeze-icons.rcc",
        "data/color-schemes/BreezeDark.colors", "data/**/konsole.notifyrc",
        "data/locale/*/LC_MESSAGES/konsole.mo", "data/locale/*/LC_MESSAGES/kxmlgui6.mo",
        "data/locale/*/LC_MESSAGES/kcoreaddons6_qt.qm", "data/kf6/searchproviders/*.desktop",
        f"{trans}/qtbase_*.qm",
    ]
    for item in (
        "platforms/qwindows.dll", "styles/breeze6.dll", "imageformats/qsvg.dll",
        "imageformats/qjpeg.dll", "iconengines/KIconEnginePlugin.dll",
        "kf6/kio/kio_file.dll", "kf6/kio/kio_http.dll", "kf6/kio/kio_ftp.dll",
        "kf6/urifilters/*.dll", "kf6/parts/*konsolepart.dll",
        "konsoleplugins/*konsole_quickcommandsplugin.dll",
        "konsoleplugins/*konsole_sshmanagerplugin.dll",
        "tls/q*backend.dll", "multimedia/*mediaplugin.dll",
    ):
        required.append(f"{plugins}/{item}")
    if want_sftp:
        required.append(f"{plugins}/kf6/kio/*sftp.dll")
    for item in (
        "QtQml", "QtQml/Models", "QtQuick", "QtQuick/Controls", "QtQuick/Controls/Basic",
        "QtQuick/Layouts", "QtQuick/Templates", "QtQuick/Shapes", "org/kde/coreaddons",
        "org/kde/kcmutils", "org/kde/kirigami", "org/kde/kirigami/delegates",
        "org/kde/newstuff", "org/kde/newstuff/private",
    ):
        required.append(f"{qml}/{item}/qmldir")
    optional = [
        f"{plugins}/networkinformation/qnetworklistmanager.dll", f"{plugins}/iconengines/qsvgicon.dll",
        f"{plugins}/kf6/ktranscript.dll", f"{plugins}/kf6/kio_dnd/*.dll", "knewstuff-dialog6.exe",
        f"{qml}/org/kde/kitemmodels/qmldir", "data/locale/*/LC_MESSAGES/konsole.mo",
    ]
    if not want_sftp:
        optional.append(f"{plugins}/kf6/kio/*sftp.dll")
    report["layout"] = {}
    for pattern in required + optional:
        if Path(pattern).is_absolute() or ".." in Path(pattern).parts:
            continue
        matches = [p for p in bundle.glob(pattern) if p.is_file() and p.stat().st_size > 0]
        report["layout"][pattern] = len(matches)
        if not matches:
            (invalid if pattern in required else warnings).append(f"No non-empty file matches {pattern}")
    qmlpath = bundle / qml
    if qmlpath.is_relative_to(bundle) and ".." not in qmlpath.parts:
        for qdir in qmlpath.rglob("qmldir"):
            for line in qdir.read_text(encoding="utf-8-sig", errors="replace").splitlines():
                match = re.match(r"^\s*(optional\s+)?plugin\s+(\S+)(?:\s+(\S+))?", line)
                if not match:
                    continue
                opt, plugin, location = match.groups()
                dll = qdir.parent / (location or "") / (plugin + ".dll")
                if not dll.is_file():
                    (warnings if opt else invalid).append(f"{qdir.relative_to(bundle)} needs plugin {plugin}")


def isolated_probe(bundle: Path, exe: Path, report: dict, sftp: bool, tempdir: Path):
    if not exe.is_file():
        report["errors"].append(f"Native probe executable {exe.name} is absent")
        return
    with tempfile.TemporaryDirectory(prefix="Konsole audit \u03a9 ", dir=tempdir) as path:
        base = Path(path)
        app = base / "portable"
        # The probe exercises Qt/KDE, not the separate PowerShell distribution.
        def link_or_copy(src, dst):
            try:
                os.link(src, dst)
            except OSError:
                shutil.copy2(src, dst)
        shutil.copytree(bundle, app, copy_function=link_or_copy, ignore=lambda directory, names: (
            set(names) & {"shells", "licenses", "sources", "docs"} if Path(directory) == bundle else set()))
        executable = app / "audit-probe.exe"
        shutil.copyfile(exe, executable)
        env = {key: os.environ[key] for key in ("SystemRoot", "WINDIR", "ComSpec", "SystemDrive") if key in os.environ}
        env.update({
            "KONSOLE_AUDIT_SCRATCH": str(base), "KONSOLE_PORTABLE_ROOT": str(base / "config"),
            "QT_FORCE_STDERR_LOGGING": "1",
            "PATH": str(system32()) + os.pathsep + str(system32().parent),
            "LOCALAPPDATA": str(base), "APPDATA": str(base), "TEMP": str(base), "TMP": str(base),
            "USERPROFILE": str(base), "HOME": str(base), "QML_DISABLE_DISK_CACHE": "1",
            "QT_LOGGING_RULES": "qt.qml.diskcache.debug=false",
        })
        command = [str(executable)] + (["--sftp"] if sftp else [])
        result = subprocess.run(command, cwd=base, env=env, capture_output=True, timeout=90,
                                creationflags=subprocess.CREATE_NO_WINDOW)
        clean = lambda data: data.decode("utf-8", "replace").replace(str(base), "<isolated>").replace(base.as_posix(), "<isolated>")
        report["probe_diagnostics"] = clean(result.stderr).splitlines()
        raw = clean(result.stdout)
        try:
            report["probe"] = json.loads(raw)
        except json.JSONDecodeError:
            report["probe"] = {"stdout": raw}
            report["errors"].append("The isolated probe did not produce a JSON report")
        if result.returncode:
            report["errors"].append(f"Isolated probe returned 0x{result.returncode & 0xffffffff:08x}")
        report["errors"].extend(report["probe"].get("failures", []))


def main():
    sys.stdout.reconfigure(errors="backslashreplace")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bundle", type=Path, help="Unpacked directory containing konsole.exe")
    parser.add_argument("--sdk", type=Path, help="Read-only optional hint for locating missing dependencies")
    parser.add_argument("--report", type=Path, help="JSON output path")
    parser.add_argument("--probe", type=Path, help="Native audit-probe.exe built against the matching Qt/KDE")
    parser.add_argument("--scratch", type=Path, default=Path(__file__).resolve().parent, help="Working directory for temporary, isolated bundle copy")
    parser.add_argument("--sftp", action="store_true", help="Require the optional KIO SFTP worker")
    parser.add_argument("--imports-only", action="store_true", help="Check recursive dependencies only")
    parser.add_argument("--hashes", action="store_true", help="Record SHA-256 of every imported binary")
    args = parser.parse_args()
    root = args.bundle.resolve(strict=True)
    if args.scratch.resolve().is_relative_to(root):
        parser.error("--scratch must be outside the tested package")
    if args.report and args.report.resolve().is_relative_to(root):
        parser.error("--report must be outside the tested package")
    report = {"errors": [], "warnings": []}
    imports(root, args.sdk, report)
    if args.hashes:
        for rel, item in report["native"].items():
            with (root / rel).open("rb") as handle:
                item["sha256"] = hashlib.file_digest(handle, "sha256").hexdigest()
    if not args.imports_only:
        layout(root, report, args.sftp)
    if args.probe:
        isolated_probe(root, args.probe.resolve(), report, args.sftp, args.scratch.resolve())
    report["passed"] = not report["errors"]
    report["summary"] = {key: len(report[key]) for key in ("native", "managed", "api_contracts", "system_libraries", "errors", "warnings")}
    if args.report:
        args.report.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(json.dumps(report["summary"], sort_keys=True))
    for issue in report["errors"]:
        print("ERROR", issue)
    for issue in report["warnings"]:
        print("WARN", issue)
    return int(not report["passed"])


if __name__ == "__main__":
    sys.exit(main())
