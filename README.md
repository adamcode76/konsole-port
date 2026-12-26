<p align="center">
  <img src="work/konsole/logo.png" width="96" height="96" alt="Konsole terminal icon">
</p>

<h1 align="center">Konsole Port</h1>

<p align="center">
  KDE’s terminal emulator, running natively on Windows 11 x64.<br>
  An independent port of Konsole 27.03.70 built with Qt 6, KDE Frameworks and Windows ConPTY.
</p>

<p align="center">
  <a href="https://github.com/adamcode76/konsole-port/releases/latest/download/Konsole-27.03.70-Windows-x64-Setup.exe"><strong>Download the installer</strong></a> &nbsp; · &nbsp;
  <a href="https://github.com/adamcode76/konsole-port/releases/latest/download/Konsole-27.03.70-Windows-x64-Portable.zip">Portable ZIP</a> &nbsp; · &nbsp;
  <a href="https://github.com/adamcode76/konsole-port/releases/latest">All downloads</a> &nbsp; · &nbsp;
  <a href="BUILD-WINDOWS.md">Build from source</a>
</p>

![Konsole Port running PowerShell 7 on Windows 11 with the Indigo Night color scheme and live background blur](docs/konsole-windows.png)

The original Konsole terminal, profile editor, tabs and split views run as a native C++ desktop app. Use PowerShell in one pane, Git Bash in another and SSH in a third. Each pane keeps its own shell and scrollback. Konsole runs without Electron, a WebView, WSL or a virtual machine.

## Install

**Windows 11 x64** · Allow about 1 GB of free space for extraction. No administrator access or separate Qt installation is required. The binaries are unsigned. Check the [SHA-256 sums](https://github.com/adamcode76/konsole-port/releases/latest/download/SHA256SUMS.txt) before running a download.

| Package | How to start |
| --- | --- |
| [Setup EXE](https://github.com/adamcode76/konsole-port/releases/latest/download/Konsole-27.03.70-Windows-x64-Setup.exe) | Run Setup, choose your Start menu and desktop shortcuts, then open **Konsole**. It installs under `%LOCALAPPDATA%\Programs\Konsole-Windows` for your account. |
| [Portable ZIP](https://github.com/adamcode76/konsole-port/releases/latest/download/Konsole-27.03.70-Windows-x64-Portable.zip) | Extract the entire archive to a writable folder. Run `Konsole-Portable\konsole.exe`. Keep the empty `konsole.portable` file beside the executable. |

Already have an earlier build? Close Konsole and its bundled shells, then uninstall the old build in **Settings → Apps → Installed apps** before running Setup. Setup preserves user profiles and leaves the default Windows terminal unchanged. Portable mode stores Qt and KDE settings beside the executable. Individual shells and CLI tools can still use their own configuration folders.

## Faster PowerShell startup

The default PowerShell 7 profile still loads your startup scripts. For a faster launch, create a second profile that skips those scripts. Standby is optional and stays off until you enable it.

1. Press **Ctrl+Shift+M** if the menu is hidden. Open **Settings -> Manage Profiles**, select **PowerShell 7**, and choose **New**.
2. Name the copy **PowerShell 7 (Quick)**. Keep the command set to `pwsh` with no arguments.
3. On **General**, edit **Environment**. Keep `KONSOLE_SHELL_INTEGRATION=1` and add `KONSOLE_FAST_START=1` on its own line. This starts PowerShell with `-NoProfile` while Konsole loads its interface.
4. For faster repeat launches, add `KONSOLE_STANDBY=1` on another line. Save the profile, select it and choose **Set as Default**. Close Konsole and open it normally once.

With standby enabled, closing the last window prepares one fresh, unused PowerShell session. Opening Konsole without arguments from your home directory can use that session once it is ready. Your previous shell and its commands are never reused. Standby used about **83 MiB** of private memory in a headless test. It does not add a Windows sign-in task.

Use `konsole.exe --separate` to bypass standby. To turn it off, switch the default back to **PowerShell 7** and close Konsole. Before upgrading or uninstalling, stop any remaining standby from another shell by running `.\konsole.exe --stop-standby` in the installation directory.

[Startup timings, test scope and limitations](docs/verification.md#startup-and-rendering-in-v270370-win2)

## Make it yours

- **Appearance** — Breeze Dark, Indigo Night and 13 pt Hack are the Windows defaults. The screenshot uses 15 pt Hack, 32% transparency and blur. The default background is opaque.
- **Blur** — Right-click the terminal, open **Edit Current Profile → Appearance**, select **Indigo Night**, then **Edit**. Raise **Background color transparency**, enable **Blur background** and choose **Apply**. Text stays opaque. Turn blur off for clear transparency.
- **PowerShell** — The interactive prompt shows `~ ❯` at home and `~\Documents ❯` below it. Set `KONSOLE_SHORT_PROMPT=0` in the profile environment to use your own prompt. Konsole leaves PowerShell startup files alone.
- **Panes and tabs** — Press **Ctrl+Shift+M** for the menu and use **View → Split View**. Press **Ctrl+Shift+T** for a tab, **Ctrl+Shift+F** to search, and **Ctrl+Shift+C** or **Ctrl+Shift+V** to copy or paste. Launch with `--show-toolbars` to display the toolbars.

## What runs inside

| Included or detected | Details |
| --- | --- |
| PowerShell 7 | Uses an installed copy when available. PowerShell 7.7.1 ships as a fallback. |
| CMD and Windows PowerShell | Uses the Windows executables. |
| Git Bash and SSH | Install Git for Windows or the Windows OpenSSH client as needed. Run `ssh user@host` inside a shell. |
| Codex CLI, Claude Code and OpenCode | Install and authenticate each tool separately. Restart Konsole to discover newly installed profiles. |

## How it works

| Component | Implementation |
| --- | --- |
| Application | [KDE Konsole](work/konsole) at [6ad9d22](https://invent.kde.org/utilities/konsole/-/commit/6ad9d22b92ce7817e1bdbfabf265b990cff7cf1b) with the [Windows changes](work/windows/konsole-windows.patch) |
| Interface | Qt 6.12.1 Widgets, KDE Frameworks 6.33.0, Breeze, Noto Sans and Hack |
| Sessions | [Windows ConPTY](work/konsole/src/ptyqt/conptyprocess.cpp), native process tracking and [shell discovery](work/konsole/src/profile/WindowsPrograms.h) |
| Graphics | [DirectComposition and DWM](work/konsole/src/WindowsWindowEffects.cpp) apply GPU blur behind the terminal |
| Packaging | [Per-user NSIS installer](work/installer/README.md) and [portable QtCore](work/qt-portable/README.md) |

**Memory at idle.** In a six-second sample of the first Windows release with one PowerShell tab, `konsole.exe` used **54.6 MiB private memory** and a 63.1 MiB working set. Including the console host and shell, the processes used 87.7 MiB private memory with PowerShell and 64.5 MiB with CMD. [See measurements, test scope and limitations](docs/verification.md).

**Compatibility.** Tested on Windows 11 x64 build 26300. Live blur uses an undocumented DWM interface and can fall back to clear transparency. Linux session accounting, POSIX signals and some D-Bus features differ on Windows. This release has no native ARM64 or 32-bit build.

## Source and licensing

[Build for Windows](BUILD-WINDOWS.md) · [Contribute](CONTRIBUTING.md) · [Report a bug](https://github.com/adamcode76/konsole-port/issues/new/choose) · [Release history](CHANGELOG.md)

Konsole Port is independently maintained and unaffiliated with KDE. The Konsole name, icon, original code and documentation belong to their respective authors. The application is distributed under [GPL-2.0-or-later](LICENSE). Individual files and bundled components retain their own terms. See [KDE’s license texts](work/konsole/LICENSES), [third-party notices](THIRD-PARTY-NOTICES.txt) and the [dependency source archive](https://github.com/adamcode76/konsole-port/releases/latest/download/Konsole-Dependency-Sources.zip).
