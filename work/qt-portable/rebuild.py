#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the local Qt6Core change from the signed MSYS2 UCRT64 source package."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


HERE = Path(__file__).resolve().parent
ARCHIVE = "mingw-w64-qt6-base-6.12.1-3.src.tar.zst"
SOURCE_SHA = "98212b2c7f5346bd762d9811d246d6822e395146f08ae9f1abeaed01da2af7e0"
QT_SHA = "cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53"
ORIGINAL_SHA = "b2e92e95d81d13bd5f26b636288a7471f5445de71ec182ad8e12d698fb48fd01"
PROJECT_PATCH = HERE / "konsole-portable.patch"
MSYS_PATCH_ORDER = ("003", "004", "005", "006", "008", "009", "011", "013", "012", "010")
ARCH_FLAGS = "-march=nocona -msahf -mtune=generic"
FLAGS = ARCH_FLAGS + " -O2 -pipe -Wp,-D_FORTIFY_SOURCE=2 -fstack-protector-strong -Wp,-D__USE_MINGW_ANSI_STDIO=1"


def sha(path: Path) -> str:
    with path.open("rb") as handle:
        return hashlib.file_digest(handle, "sha256").hexdigest()


def require_sha(path: Path, expected: str):
    actual = sha(path)
    if actual != expected:
        raise RuntimeError(f"SHA-256 for {path}: expected {expected}, got {actual}")


def run(*items, **kwargs):
    command = subprocess.list2cmdline([str(it) for it in items])
    encoding = sys.stdout.encoding or "utf-8"
    print("+", command.encode(encoding, errors="backslashreplace").decode(encoding), flush=True)
    subprocess.run([str(it) for it in items], check=True, **kwargs)


def find_patch() -> Path:
    path = shutil.which("patch.exe")
    if path:
        return Path(path)
    git = shutil.which("git.exe")
    if git:
        for parent in Path(git).parents:
            path = parent / "usr" / "bin" / "patch.exe"
            if path.is_file():
                return path
    raise FileNotFoundError("Install Git for Windows or MSYS2 patch and add it to PATH.")


def prepare(archive: Path, root: Path):
    require_sha(archive, SOURCE_SHA)
    root.mkdir(parents=True, exist_ok=True)
    pkg = root / "pkg"
    src = root / "src"
    tracked = src / "src/corelib/io/qstandardpaths_win.cpp"
    stamp = root / "prepared.json"
    if stamp.is_file():
        metadata = json.loads(stamp.read_text(encoding="utf-8"))
        require_sha(PROJECT_PATCH, metadata["patch"])
        require_sha(tracked, metadata["qstandardpaths_win.cpp"])
        return
    if pkg.exists() or src.exists():
        raise RuntimeError(f"Use a fresh --work directory. Existing, unverified source tree in {root}.")
    pkg.mkdir()
    src.mkdir()
    tar = Path(os.environ["SystemRoot"]) / "System32" / "tar.exe"
    run(tar, "-xf", archive, "--strip-components=1", "-C", pkg)
    upstream = pkg / "qtbase-everywhere-src-6.12.1.tar.xz"
    require_sha(upstream, QT_SHA)
    run(tar, "-xf", upstream, "--strip-components=1", "-C", src)
    apply_patches(root)


def apply_patches(root: Path):
    patch = find_patch()
    pkg, src = root / "pkg", root / "src"
    stamp = root / "prepared.json"
    tracked = src / "src/corelib/io/qstandardpaths_win.cpp"
    require_sha(tracked, ORIGINAL_SHA)
    for number in MSYS_PATCH_ORDER:
        patchfile, = pkg.glob(f"{number}-*.patch")
        run(patch, "--batch", "--forward", "--no-backup-if-mismatch", "-p1", "-i", patchfile, cwd=src)
    qmake = src / "mkspecs/win32-g++/qmake.conf"
    text = qmake.read_text(encoding="utf-8")
    for name in ("QMAKE_CFLAGS", "QMAKE_CXXFLAGS"):
        text, count = re.subn(
            rf"^{name} .*= (.*)$",
            rf"{name}            = \g<1> {ARCH_FLAGS} -Wa,-mbig-obj",
            text,
            flags=re.MULTILINE,
        )
        if count != 1:
            raise RuntimeError(f"Cannot match {name} in {qmake}")
    qmake.write_text(text, encoding="utf-8", newline="\n")
    run(patch, "--batch", "--forward", "--fuzz=0", "-p1", "-i", PROJECT_PATCH, cwd=src)
    metadata = {"archive": SOURCE_SHA, "qtbase": QT_SHA, "patch": sha(PROJECT_PATCH), "qstandardpaths_win.cpp": sha(tracked)}
    stamp.write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")


def environment(sdk: Path, jobs: int):
    env = os.environ.copy()
    for variable in ("CMAKE_TOOLCHAIN_FILE", "CMAKE_GENERATOR", "QTDIR", "QT_PLUGIN_PATH",
                     "QT_QPA_PLATFORM_PLUGIN_PATH", "KONSOLE_PORTABLE_ROOT", "PKG_CONFIG_PATH",
                     "PKG_CONFIG_LIBDIR", "LDFLAGS", "CPPFLAGS", "CMAKE_PREFIX_PATH"):
        env.pop(variable, None)
    env["PATH"] = str(sdk / "bin") + os.pathsep + env["PATH"]
    env["CC"] = str(sdk / "bin/gcc.exe")
    env["CXX"] = str(sdk / "bin/g++.exe")
    env["CFLAGS"] = FLAGS
    env["CXXFLAGS"] = FLAGS
    env["CMAKE_BUILD_PARALLEL_LEVEL"] = str(jobs)
    env["PKG_CONFIG_PATH"] = os.pathsep.join(str(sdk / p) for p in ("lib/pkgconfig", "share/pkgconfig"))
    return env


def configure(sdk: Path, root: Path, jobs: int, env):
    positive = """
        system_doubleconversion system_freetype system_jpeg system_harfbuzz system_pcre2
        system_png system_sqlite system_zlib zstd openssl opengl opengl_desktop dbus glib icu
        pkg_config vulkan sql_sqlite sql_odbc regularexpression cxx20 windows_ioring cpp_winrt
        force_debug_info separate_debug_info
    """.split()
    negative = "egl gtk3 sql_ibase sql_mysql sql_psql".split()
    # Match the UCRT64 PKGBUILD. Exclude SQL plugins unrelated to QtCore and
    # reuse the signed Qt host tools instead of rebuilding them.
    run(
        sdk / "bin/cmake.exe", "-S", root / "src", "-B", root / "b", "-GNinja", "-Wno-dev",
        "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
        "-DCMAKE_INSTALL_PREFIX=/ucrt64",
        "-DCMAKE_PREFIX_PATH=" + sdk.as_posix(),
        "-DQT_HOST_PATH=" + sdk.as_posix(),
        "-DQT_QMAKE_TARGET_MKSPEC=win32-g++",
        "-DINSTALL_INCLUDEDIR=include/qt6",
        "-DINSTALL_ARCHDATADIR=share/qt6",
        "-DINSTALL_DATADIR=share/qt6",
        "-DINSTALL_MKSPECSDIR=share/qt6/mkspecs",
        "-DINSTALL_DESCRIPTIONSDIR=share/qt6/modules",
        "-DQT_BUILD_EXAMPLES=OFF",
        "-DQT_BUILD_TESTS=OFF",
        "-DCMAKE_AUTOGEN_PARALLEL=" + str(jobs),
        "-DQT_BUILD_TOOLS_BY_DEFAULT=OFF",
        *[f"-DFEATURE_{name}=ON" for name in positive],
        *[f"-DFEATURE_{name}=OFF" for name in negative],
        cwd=root, env=env,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, required=True, help="UCRT64 prefix containing bin/g++.exe")
    parser.add_argument("--package", type=Path, required=True, help=ARCHIVE)
    parser.add_argument("--work", type=Path, default=HERE / "out", help="Empty directory for an initial build")
    parser.add_argument("--jobs", type=int, default=4)
    only = parser.add_mutually_exclusive_group()
    only.add_argument("--prepare-only", action="store_true")
    only.add_argument("--configure-only", action="store_true")
    only.add_argument("--verify-only", action="store_true")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be a positive integer")
    sdk, root = args.sdk.resolve(), args.work.resolve()
    prepare(args.package.resolve(), root)
    if args.prepare_only:
        return
    env = environment(sdk, args.jobs)
    if not args.verify_only:
        configure(sdk, root, args.jobs, env)
        if args.configure_only:
            return
        run(sdk / "bin/cmake.exe", "--build", root / "b", "--target", "Core", "--parallel", args.jobs,
            cwd=root, env=env)
        run(sdk / "bin/strip.exe", "--strip-unneeded", "-o", root / "Qt6Core.dll", root / "b/bin/Qt6Core.dll",
            cwd=root, env=env)
        from normalize import normalize
        normalize(root / "Qt6Core.dll", sdk)
    run(sys.executable, HERE / "verify.py", "--sdk", sdk, "--work", root, cwd=root, env=env)
    print(f"Verified {root / 'Qt6Core.dll'}  SHA-256 {sha(root / 'Qt6Core.dll')}")


if __name__ == "__main__":
    main()
