#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare the Windows Qt DLL exports and exercise each supported settings mode."""

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

import pefile
from rebuild import HERE, environment, run, sha


def symbols(dll):
    with pefile.PE(str(dll), fast_load=True) as pe:
        if pe.FILE_HEADER.Machine != 0x8664:
            raise RuntimeError(f"Expected a PE x64 image at {dll}")
        pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"],
                                                pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"]])
        return ({symbol.name: symbol.ordinal for symbol in pe.DIRECTORY_ENTRY_EXPORT.symbols},
                {group.dll.decode("ascii").lower() for group in pe.DIRECTORY_ENTRY_IMPORT})


def test(root, sdk):
    stock, modified = sdk / "bin/Qt6Core.dll", root / "Qt6Core.dll"
    before, orig_imports = symbols(stock)
    after, new_imports = symbols(modified)
    if before != after:
        raise RuntimeError(f"Qt export differences: {len(before)=}, {len(after)=}, "
                           f"missing {sorted(before.keys() - after.keys())[:6]}, "
                           f"added {sorted(after.keys() - before.keys())[:6]}, "
                           f"ordinal changes {sum(before[s] != after[s] for s in before.keys() & after.keys())}")
    env = environment(sdk, 1)
    cases = []
    with tempfile.TemporaryDirectory(prefix="Qt portable ", dir=root) as temp:
        path = Path(temp)
        binpath = path / "Konsole Ł あ"
        binpath.mkdir()
        exe = binpath / "probe.exe"
        run(sdk / "bin/g++.exe", "-std=c++20", "-O2", "-DQT_NO_DEBUG", "-I" + str(sdk / "include/qt6"),
            "-I" + str(sdk / "include/qt6/QtCore"), HERE / "probe.cpp", "-L" + str(sdk / "lib"),
            "-lQt6Core", "-o", path / "probe.exe", cwd=path, env=env)
        (path / "probe.exe").rename(exe)

        def probe(overrides=None):
            result = subprocess.check_output([exe], cwd=path, env=env | (overrides or {}), timeout=20)
            return json.loads(result.decode("utf-8"))

        # The cwd contains a decoy marker for every run.
        (path / "konsole.portable").touch()
        shutil.copyfile(stock, binpath / "Qt6Core.dll")
        reference = probe()
        if reference["version"] != "6.12.1":
            raise RuntimeError("The SDK version differs from 6.12.1")
        shutil.copyfile(modified, binpath / "Qt6Core.dll")

        def check(label, expected_root=None, override=None):
            result = probe({"KONSOLE_PORTABLE_ROOT": override} if override is not None else None)
            expected = json.loads(json.dumps(reference))
            if expected_root is not None:
                base = expected_root.as_posix()
                expected["early"] = base
                expected["search"][0] = base
                expected["test"] = base + "/qttest"
                for i, suffix in {9: "/KDE/konsole", 10: "/KDE/konsole/cache", 11: "",
                                  13: "/KDE/konsole", 15: "/cache", 16: "", 17: "/KDE/konsole",
                                  18: "/KDE/konsole", 21: "/KDE/konsole/State", 22: "/State"}.items():
                    expected["writable"][i] = base + suffix
            if result != expected:
                raise RuntimeError(f"{label}: differing fields {[key for key in result if result[key] != expected[key]]}, "
                                   f"writable indices {[i for i, item in enumerate(result['writable']) if item != expected['writable'][i]]}")
            cases.append(label)

        marker = binpath / "konsole.portable"
        check("unmodified installed paths and ignored cwd marker")
        marker.mkdir()
        check("ignore marker directory")
        marker.rmdir()
        check("ignore relative override", override="settings")
        check("ignore drive-relative override", override="C:settings")
        check("ignore single-root override", override=r"\settings")
        check("ignore Qt resource override", override=":/settings")
        isolated = path / "Isolated Δ"
        check("explicit isolated root", isolated, str(isolated))
        marker.touch()
        check("portable settings", binpath / "settings")
        check("portable with invalid override", binpath / "settings", "settings")
        check("absolute override takes priority", isolated, str(isolated) + "/./")

    return {"sdk_dll_sha256": sha(stock), "portable_dll_sha256": sha(modified),
            "unchanged_named_exports_and_ordinals": len(before),
            "added_import_dlls": sorted(new_imports - orig_imports), "removed_import_dlls": sorted(orig_imports - new_imports),
            "cases_passed": cases}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--work", type=Path, required=True)
    args = parser.parse_args()
    output = json.dumps(test(args.work.resolve(), args.sdk.resolve()), indent=2)
    (args.work / "verification.json").write_text(output + "\n", encoding="utf-8")
    print(output)
