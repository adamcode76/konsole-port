# QtCore for the Windows Konsole package

## Change made on 2026-12-24

This distribution uses a locally rebuilt, dynamically linked Qt 6.12.1 Core library. The patch in `konsole-portable.patch` changes only QtBase's Windows implementation of `QStandardPaths`. It is distributed under the license options in the original source file, including LGPL-3.0-only. The original Qt copyright and license notices are retained. The build scripts and verification probe use the MIT license in this directory.

If a regular `konsole.portable` file exists beside the executable, Qt's writable Local and Roaming AppData paths use a `settings` folder beside it. Cache and state paths keep their Qt subdirectories. With no marker, Qt uses the normal per-user Windows locations. For isolated testing, `KONSOLE_PORTABLE_ROOT` can explicitly name a drive-qualified absolute directory. This takes precedence over the marker. Qt reads these choices once per process. Avoid setting this test variable globally.

Home, documents, temporary files and the shell's working directory keep their normal semantics. This setting does not redirect files written independently by a shell, CLI program or Windows. Extract the portable archive to a writable directory.

## Rebuilding the DLL

Start in a Windows PowerShell session with Git for Windows and its GNU `patch.exe` available. Use an MSYS2 UCRT64 prefix containing GCC, Ninja, CMake, pkgconf, Qt 6.12.1-3 base and dependencies, cppwinrt, xmlstarlet, Python 3.11 or later, and python-pefile. All scripts run natively on Windows. Use an empty, short, writeable directory for the first build, and supply the same directory for incremental rebuilds.

The source is [the MSYS2 QtBase archive](https://repo.msys2.org/mingw/sources/mingw-w64-qt6-base-6.12.1-3.src.tar.zst). The archive includes Qt sources, licenses, packaging recipe and every MSYS2 patch used by this build.

| File | SHA-256 |
| --- | --- |
| `mingw-w64-qt6-base-6.12.1-3.src.tar.zst` | `98212b2c7f5346bd762d9811d246d6822e395146f08ae9f1abeaed01da2af7e0` |
| `qtbase-everywhere-src-6.12.1.tar.xz` | `cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53` |

Example command with the script and source package in the current directory.

```powershell
& C:\msys64\ucrt64\bin\python.exe .\rebuild.py --sdk C:\msys64\ucrt64 --package .\mingw-w64-qt6-base-6.12.1-3.src.tar.zst --work C:\build\qtcore --jobs 4
```

The script validates both archives and the unmodified Qt source file, applies the original package patches in recipe order, then applies the local patch with zero fuzz. It uses the SDK's Qt host tools, excludes unrelated SQL driver builds and targets the shared `Core` library alone. It leaves the SDK untouched. The final `Qt6Core.dll` and `verification.json` appear in the specified work directory. The test compares the DLL's exported names and ordinals with the original UCRT64 package. A native probe compares Windows directories, search order, test mode and marker behavior in a path containing spaces and Unicode.

To replace or relink this LGPL component, close Konsole and its helpers, back up the original `Qt6Core.dll`, then copy the rebuilt ABI-compatible DLL into the directory containing `konsole.exe`. The original MSYS2 DLL also works with Konsole and will use ordinary per-user paths.
After stripping the locally built DLL, normalize.py replaces absolute GCC and WinRT include prefixes in diagnostic strings with a fixed-width generic SDK label and updates the PE checksum. This keeps workstation paths out of release binaries. The verification probe then tests the resulting DLL.
