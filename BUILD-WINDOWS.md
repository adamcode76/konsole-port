# Konsole 27.03.70 on Windows 11 x64

Unofficial build from [KDE Konsole](https://invent.kde.org/utilities/konsole) at revision `6ad9d22b92ce7817e1bdbfabf265b990cff7cf1b`. The working source in `work/konsole` already includes the Windows changes for `v27.03.70-win.2`. The original tree was also built independently before patching. The separate patch in `work/windows/konsole-windows.patch` applies to that revision. Use either the included tree or a clean checkout with the patch applied once.

## Contents

* `work/konsole` includes the Qt main window, views, settings, profiles, terminal emulator, color schemes, translations, tests, documentation and Konsole plugins. Windows changes cover native activation, process tracking, ConPTY I/O and lifecycle, shell detection, argument quoting, Unicode paths, per-pixel alpha, system backdrop, Breeze initialization, display update scheduling and tests.
* `work/qt-portable` holds the QtBase patch, build tool and verification source. The full QtBase source is in the accompanying Konsole-Dependency-Sources.zip. Only the dynamically linked Core library was locally rebuilt.
* `work/bundle-audit/kio-extras-21309c7.tar.gz` is upstream [KIO Extras](https://invent.kde.org/network/kio-extras) revision `21309c7183919282b788640ea55cd6ddcee706dc`. Only its SFTP plugin was built, using `work/sftp/CMakeLists.txt`.
* `work/fonts`, `work/conpty-redist` and `work/compliance` document third-party components. The PowerShell 7.7.1 and Microsoft ConPTY 1.25.261221001 redistributables are unmodified. Their download hashes and source repository references accompany the release. The AI tools, Git for Windows and Windows OpenSSH are detected locally.
* `work/windows` contains staging, packaging, source and test helpers. The installer is in `work/installer`. More harnesses are under `work/tests`, `work/gui-tests`, `work/cli-tests`, `work/bundle-audit` and `work/bench`.
* Preserve COPYING, COPYING.LIB, COPYING.DOC, LICENSES, the per-file SPDX terms, third-party notices and corresponding sources when redistributing. Konsole uses GPL-2.0-or-later with individual components under their stated licenses. Qt and KDE shared libraries remain replaceable. See the QtCore README for relinking.

## Rebuild

Use a short, writable path without spaces for the build SDK and build directory. The unpacked application supports spaces. Use PowerShell 7, a current MSYS2 installation with its keyring initialized, Git for Windows, Python 3.11+, Node.js and 7-Zip. Commands start in the directory containing this file. Put Konsole-Dependency-Sources.zip here too. You can use an existing UCRT64 prefix. For a private SDK, run the following from an MSYS2 shell in the project root. The SDK and signed package database double as the inputs to the license tool.

```sh
mkdir -p work/sdk/var/lib/pacman work/sdk/var/cache/pacman/pkg work/fast/extra
bash work/pac.sh -Sy
bash work/pac.sh -S $(tr -d '\r' < work/pkg.txt)
```

The actual build used UCRT64 GCC 16.2.0, Qt 6.12.1 and KDE Frameworks 6.33.0. MSYS2 is rolling. The exact package names, versions, download locations and SHA-256 values are in `work/compliance/reports/catalog.json`. Keep the matching packages in the private cache for the compliance step. The scripts can also use a normal installation with KONSOLE_SDK set to its MSYS2 root. The supplied Qt rebuild recipe checks the exact QtBase archive and requires that binary toolchain version. See `work/qt-portable/README.md`.

```powershell
$ErrorActionPreference = 'Stop'
$Sdk = (Resolve-Path work/sdk/ucrt64).Path
py -3.11 -m venv work/test-py
$Python = (Resolve-Path work/test-py/Scripts/python.exe).Path
& $Python -m pip install pefile Pillow pywin32 numpy psutil paramiko
& work/windows/Get-Assets.ps1
& work/windows/Relocate-DocTools.ps1 -Sdk $Sdk
& "$env:ProgramFiles/7-Zip/7z.exe" e Konsole-Dependency-Sources.zip archives/mingw-w64-qt6-base-6.12.1-3.src.tar.zst -owork/downloads
& $Python work/qt-portable/rebuild.py --sdk $Sdk --package work/downloads/mingw-w64-qt6-base-6.12.1-3.src.tar.zst --work work/qt-rebuild --jobs 4
& work/windows/Build-Release.ps1 -Sdk $Sdk -Python $Python -QtCore work/qt-rebuild/Qt6Core.dll
```

To compile just the app and tests after preparing the SDK, set `$env:KONSOLE_BUILD_PYTHON = $Python` and run `& work/windows/Build-Konsole.ps1 -Sdk $Sdk -GuiTests work/gui-tests`. This configures CMake with Ninja and installs into `work/install`. Use the MinGW compiler and tools from the same prefix. The linker compatibility flags handle duplicate MinGW import definitions. The release helper builds the original KDE SFTP module, assembles the runtime and licenses, then generates an unsigned per-user NSIS installer and a portable ZIP in `outputs`. The shipped builds were produced and tested in stages. This combined convenience script has not been run on a second clean computer.

## Verification

```powershell
$env:PATH = "$PWD/work/b/bin;$PWD/work/stage;$Sdk/bin;$env:PATH"
$env:QT_PLUGIN_PATH = "$PWD/work/stage/plugins"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$PWD/work/stage/plugins/platforms"
$env:QML_IMPORT_PATH = "$PWD/work/stage/qml"
$env:KONSOLE_PORTABLE_ROOT = "$PWD/work/test-settings"
ctest.exe --test-dir work/b -j 3 --timeout 60 --output-on-failure
cmake.exe --build work/b --target KonsoleWindowsGuiTest
& $Python work/bundle-audit/audit.py work/stage --sdk $Sdk --sftp --report work/audit.json
& $Python work/cli-tests/run.py --konsole work/stage/konsole.exe
& work/bench/Run.ps1 -Sdk $Sdk -Runtime work/stage -ConptyBin work/conpty-redist -Runs 2
```

For GUI testing, copy the test EXE into a disposable runtime copy, put the SDK Qt6Test.dll on PATH, and assign a writable directory to KONSOLE_GUI_TEST_OUTPUT. Run the test EXE on the interactive Windows desktop. Avoid adding test binaries to the release. Build the optional native audit probe using the separate CMake project in `work/bundle-audit` and pass its EXE to audit.py with --probe. The shell/CLI tests use local developer tools and an isolated loopback SSH server. No API credentials are needed. The installer fixture substitutes test paths. Run the file comparison tool only after the actual per-user installation.

## Behavior specific to Windows

The Windows user defaults are the Indigo Night terminal palette, 13 pt Hack, hidden toolbars and a session-only PowerShell 7 prompt. The standard Breeze terminal scheme remains available. Use --show-toolbars to start with the toolbars visible. Set KONSOLE_SHORT_PROMPT=0 in the PowerShell 7 profile environment to keep the shell's own prompt. The original profile editor adjusts transparency. The terminal painter keeps glyphs and chrome opaque while DWM composites the background. Blur background uses DirectComposition Gaussian blur on live DWM visuals. It depends on an undocumented shared thumbnail export in dwmapi.dll (ordinal 147), tested on Windows 11 build 26300. When the compositor path is unavailable the terminal falls back to normal transparency. Windows provides the title bar and snap controls. Linux-only integrations such as utmp, process signals and session D-Bus have different or unavailable Windows equivalents. Use a native OpenSSH client for SSH. Portable mode stores Qt and KDE configuration beside the EXE, while each external shell and CLI can still use its own normal configuration paths.
