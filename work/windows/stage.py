# SPDX-License-Identifier: GPL-2.0-or-later
"""Assemble a relocatable MinGW x64 release. Run with a clean destination."""
import argparse
import collections
import os
from pathlib import Path
import shutil
import pefile


def copy_file(source, target):
    if not source.is_file():
        raise FileNotFoundError(source)
    target.parent.mkdir(parents=True, exist_ok=True)
    if target.exists():
        a, b = source.stat(), target.stat()
        if (a.st_size, a.st_mtime_ns) == (b.st_size, b.st_mtime_ns):
            return
    shutil.copy2(source, target)


def tree(source, target, only=None):
    if not source.is_dir():
        raise FileNotFoundError(source)
    for item in source.rglob("*"):
        if item.is_file() and (only is None or only(item)):
            copy_file(item, target / item.relative_to(source))


def imports(binary):
    with pefile.PE(str(binary), fast_load=True) as image:
        if image.FILE_HEADER.Machine != 0x8664:
            raise RuntimeError(f"Unexpected architecture for {binary}")
        image.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"]], import_dllnames_only=True)
        for table in getattr(image, "DIRECTORY_ENTRY_IMPORT", ()):
            yield table.dll.decode("ascii")


def dependencies(destination, sdk, roots=None):
    todo = collections.deque(f for f in (roots if roots is not None else destination.rglob("*"))
                             if f.suffix.lower() in (".dll", ".exe") and
                             "pwsh" not in f.relative_to(destination).parts)
    seen = set()
    system = Path(os.environ["SystemRoot"]) / "System32"
    while todo:
        binary = todo.popleft()
        if binary in seen:
            continue
        seen.add(binary)
        for name in imports(binary):
            if name.lower() in ("msys-2.0.dll", "cygwin1.dll"):
                raise RuntimeError(f"{binary} imports {name}")
            if name.lower().startswith(("api-ms-", "ext-ms-")):
                continue
            if (binary.parent / name).exists() or (destination / name).exists():
                continue
            if (sdk / "bin" / name).is_file():
                copy_file(sdk / "bin" / name, destination / name)
                todo.append(destination / name)
            elif not (system / name).exists():
                raise FileNotFoundError(f"{name} required by {binary}")
    print(f"Checked recursive imports for {len(seen)} x64 images.")


def runtime(sdk, destination, assets):
    qt = sdk / "share" / "qt6"
    for tool in ("kioworker", "kbuildsycoca6", "knewstuff-dialog6", "kconf_update"):
        copy_file(sdk / "bin" / (tool + ".exe"), destination / (tool + ".exe"))
    for relative in ("platforms/qwindows.dll", "iconengines", "imageformats", "styles/breeze6.dll",
                     "multimedia/windowsmediaplugin.dll", "networkinformation", "tls/qschannelbackend.dll",
                     "kf6/kio", "kf6/kio_dnd", "kf6/urifilters", "kf6/ktranscript.dll",
                     "kf6/sonnet/sonnet_ispellchecker.dll", "sqldrivers/qsqlite.dll"):
        source = qt / "plugins" / relative
        target = destination / "plugins" / relative
        if source.is_file():
            copy_file(source, target)
        else:
            tree(source, target, lambda f: f.suffix.lower() == ".dll")
    # QIcon resolves its theme engine before QApplication has read qt.conf.
    # Make the native KDE engine discoverable alongside Qt's SVG plugin.
    copy_file(qt / "plugins/kiconthemes6/iconengines/KIconEnginePlugin.dll",
              destination / "plugins/iconengines/KIconEnginePlugin.dll")
    for relative in ("QML", "QtCore", "QtQml", "QtQuick", "Qt5Compat", "org/kde"):
        tree(qt / "qml" / relative, destination / "qml" / relative,
             lambda f: f.suffix.lower() not in (".qmltypes", ".pdb", ".a", ".lib", ".prl"))
    for name in ("kf6", "color-schemes", "locale", "kstyle", "icons/breeze"):
        tree(sdk / "bin/data" / name, destination / "data" / name)
    copy_file(sdk / "bin/data/icontheme.rcc", destination / "data/icontheme.rcc")
    tree(qt / "translations", destination / "translations",
         lambda f: f.name.startswith(("qt_", "qtbase_", "qtdeclarative_", "qtmultimedia_", "qtsvg_")) and f.suffix == ".qm")
    tree(assets / "fonts", destination / "data/fonts")
    copy_file(assets / "sftp/b/bin/kf6/kio/libsftp.dll",
              destination / "plugins/kf6/kio/libsftp.dll")
    tree(assets / "shells/pwsh", destination / "shells/pwsh")
    for name in ("conpty.dll", "OpenConsole.exe"):
        copy_file(assets / "conpty-redist" / name, destination / name)
    (destination / "qt.conf").write_text(
        "[Paths]\nPrefix=.\nPlugins=plugins\nQmlImports=qml\nTranslations=translations\n"
        "Binaries=.\nLibraryExecutables=.\nLibraries=.\nData=data\nArchData=.\n"
        "\n[Platforms]\nWindowsArguments=fontengine=freetype\n", encoding="utf-8")


def application(prefix, destination):
    for pattern in ("konsole.exe", "*konsole*.dll", "konsole_conpty_clear.exe"):
        matches = list((prefix / "bin").glob(pattern))
        if not matches:
            raise FileNotFoundError(prefix / "bin" / pattern)
        for item in matches:
            copy_file(item, destination / item.name)
    tree(prefix / "bin/data", destination / "data")
    tree(prefix / "bin/shells", destination / "shells")
    tree(prefix / "share/qt6/plugins", destination / "plugins", lambda f: f.suffix.lower() == ".dll")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--assets", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--install", type=Path)
    parser.add_argument("--dest", type=Path, required=True)
    parser.add_argument("--app-only", action="store_true")
    parser.add_argument("--portable-core", type=Path)
    options = parser.parse_args()
    options.dest.mkdir(parents=True, exist_ok=True)
    if not options.app_only:
        runtime(options.sdk, options.dest, options.assets)
    if options.install:
        application(options.install, options.dest)
    if options.portable_core:
        copy_file(options.portable_core, options.dest / "Qt6Core.dll")
    dependencies(options.dest, options.sdk)
