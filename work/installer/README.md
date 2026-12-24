# Konsole Windows installer

This is an unofficial, locally modified Windows 11 x64 build of KDE Konsole. The installer uses a 64-bit Unicode NSIS stub, the original Konsole icons and solid zlib compression. It requires no administrator rights. It leaves Windows Terminal settings and file associations unchanged.

## Build

Use PowerShell 7.2 or later and MSYS2 UCRT64 packages `mingw-w64-ucrt-x86_64-nsis` and `mingw-w64-ucrt-x86_64-icoutils`. The tested compiler was NSIS 3.13-3. Supply a finished payload containing `konsole.exe` at its root, including runtime dependencies and notices. The script generates a SHA-256 payload identifier, packs the files and reports the setup executable’s SHA-256. It does not sign the binary.

From the original project directory run

```powershell
& .\work\installer\Build-Installer.ps1 -Payload .\work\stage -Output .\outputs\Konsole-27.03.70-Windows-x64-Setup.exe -Version 27.03.70 -SourceRoot .\work\konsole -Tools .\work\sdk\ucrt64\bin
```

For another source layout, set `-SourceRoot` to the KDE source directory containing `data\icons` and `-Tools` to the directory containing `makensis.exe` and `icotool.exe`. An existing Konsole icon can be supplied with `-Icon`. Keep `Build-Installer.ps1`, `Environment.nsh` and `Konsole.nsi` together. Use an output path outside the input directory. The builder refuses reparse points and reserved installer filenames. Keep the payload unchanged while compiling.

## Installation and removal

Setup extracts into a private staging directory and renames it to `%LOCALAPPDATA%\Programs\Konsole-Windows`. It registers the current user’s copy under `HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\Konsole-Windows`. Desktop and Start menu shortcuts are selected by default and open in the user’s profile directory. A conflicting shortcut gets an alternate name. An identical setup can add missing shortcuts. To install a different build, close Konsole and its bundled shells and remove the previous copy in **Settings → Apps → Installed apps** first.

Use `/S` for a silent installation or removal. Do not override the install path. The uninstaller at `%LOCALAPPDATA%\Programs\Konsole-Windows\Uninstall.exe` uses explicit file paths compiled from the payload and removes empty directories only. It checks shortcut targets before deleting links. Profiles, settings and unrelated files are preserved. If an installation directory remains because of added files, move those files to a safe location before reinstalling.

## Isolated checks

`Test-Installer.ps1` requires PowerShell 7.4 or later. It builds a dummy payload and substitutes a file-backed registration record and workspace-local shortcut folders for the production environment. It exercises path and file handling, repeat installation, shortcut ownership, locked executables and substituted junctions. Its generated `test-run-*` directory is a fixture and should be excluded from source archives.

```powershell
& .\work\installer\Test-Installer.ps1 -SourceRoot .\work\konsole -Tools .\work\sdk\ucrt64\bin
```

## References

The scripts follow the [NSIS scripting reference](https://nsis.sourceforge.io/Docs/Chapter4.html), [Modern UI 2 documentation](https://nsis.sourceforge.io/Docs/Modern%20UI%202/Readme.html) and [Windows uninstall registration fields](https://learn.microsoft.com/en-us/windows/win32/msi/uninstall-registry-key). The installer scripts use GPL-2.0-or-later. NSIS and its compression components retain their separate upstream licenses.

