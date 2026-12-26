# Windows release verification

The release targets **Windows 11 x64**. The checks below ran on one Windows 11 build 26300 desktop. Windows editions, display drivers, accessibility settings and enterprise policies can change the result.

## Startup and rendering in v27.03.70-win.2

The Windows build passed all **22 CTest cases** and **nine CLI checks** with Qt running offscreen. The CLI checks covered argument passing, CMD, batch files, PowerShell, Git Bash, loopback SSH, Codex CLI, Claude Code and OpenCode. The AI tool checks used local help or version commands.

| Measurement | Samples | Median | Range |
| --- | ---: | ---: | ---: |
| Regular PowerShell 7, launch to prompt | 4 | 2.40 s | 2.21-2.72 s |
| Quick PowerShell 7, launch to prompt | 4 | 1.33 s | 1.21-1.42 s |
| Launch to activation of a prepared session | 3 | 145 ms | 144-152 ms |

The first two rows measure elapsed time until the short prompt arrived through ConPTY, using the regular profile and a copy with `KONSOLE_FAST_START=1`. The regular profile runs local startup scripts, so its timing depends on the machine. The standby test waited for the new shell to reach its prompt before timing a second launch. The host and its children used 82.7-82.8 MiB of private memory while waiting. The test checked that activation kept the same unused PowerShell process and that `--stop-standby` shut down a separate unused session.

These measurements exclude desktop presentation and physical keyboard latency. The first-paint change, automatic replenishment after closing a visible window and live blur were not retested on the desktop for this update. See the [profile setup instructions](../README.md#faster-powershell-startup) to try standby.

[Rendering benchmarks](performance.md) compare the first release with the performance changes before the startup changes. The parser ran faster in this sample, and the 95th percentile for direct terminal updates increased. The table preserves both results.

## Memory and CPU in v27.03.70-win.1

The [idle probe](../work/bench/idle.py) launched the packaged application with an isolated settings directory, one tab, the default opaque background and a restricted system PATH. Each session settled for three seconds before a six-second CPU sample. The memory values are point readings taken at the end. PowerShell ran with `-NoLogo -NoProfile`. CMD ran with `/d /q`.

| Process | Private MiB with CMD | Private MiB with PowerShell | Working set MiB with CMD | Working set MiB with PowerShell |
| --- | ---: | ---: | ---: | ---: |
| konsole.exe | 54.7 | 54.6 | 63.2 | 63.1 |
| OpenConsole.exe | 2.3 | 2.3 | 11.1 | 11.0 |
| Shell | 7.5 | 30.8 | 7.9 | 86.8 |
| **Combined private memory** | **64.5** | **87.7** | | |

In this sample, using CMD saved 23.2 MiB of private memory across the three processes. The shell accounts for almost the entire difference. The CPU counter reported 0.000% of machine capacity for each process during the idle interval. Short samples can round small amounts of CPU time to zero. Working sets include shared pages. The test does not measure GPU allocations, compositor costs, active workloads or other terminal emulators.

[Raw sample](idle.json) · [Earlier upstream comparison](benchmark.md)

The earlier two-run comparison used the upstream Windows build as the baseline. Median Qt key event to echoed display-model update fell from 11.983 ms to 0.476 ms. The full-viewport repaint median rose from 6.57 ms to 6.68 ms. These numbers predate the final blur changes and exclude display scanout. The test display ran at 75 Hz.

## What was exercised in v27.03.70-win.1

| Area | Evidence and scope |
| --- | --- |
| Runtime | The [dependency audit](../work/bundle-audit/audit.py) found 280 native images and 521 managed assemblies in the extracted release. It reported no unresolved imports, errors or warnings on the test machine. |
| Packaging | The EXE payload and portable ZIP matched byte for byte across 7,193 files. The ZIP adds an empty `konsole.portable` marker. |
| Settings | [QtCore verification](../work/qt-portable/verification.json) passed 10 cases, including Unicode and spaces. All 6,906 named exports and ordinals matched the SDK library. |
| Installer | The [isolated installer test](../work/installer/Test-Installer.ps1) passed 16 checks including locked files, repeat installation, owned shortcuts, junction handling and preserving unrelated files. A second run installed the complete payload plus two fixture files, verified all 7,195 files by SHA-256 and uninstalled them. Both runs used isolated shortcuts and file-backed registration. |
| CLI | All nine [CLI tests](../work/cli-tests/run.py) passed with the release payload. These covered argument handling, CMD, batch, PowerShell, Git Bash, loopback SSH and help or version output from Codex CLI, Claude Code and OpenCode. No paid sessions or external SSH servers were used. |
| Terminal and GUI | All 22 CTest cases passed with the release libraries on the search path. All 12 QtTest entries passed in an isolated runtime copy, including setup, cleanup, splits, tab shortcuts, search, opacity and zoom. |
| Blur | The [backdrop test](../work/windows/glass-test.py) exercised fine and coarse stripes, opaque text, moving, resizing, stacking and a transparent overlay. At 41% transparency the standard deviation of the red channel across the fine stripes fell from 49 to 0 when blur was enabled. [Raw readings](blur.json). |

## Limits

- The application uses an undocumented DWM shared thumbnail export at ordinal 147. Windows updates may change it. Clear transparency is the fallback when the blur path is unavailable.
- The terminal uses native Windows title bars. Linux-only integrations have different platform behavior. No claim of pixel parity with KWin is made.
- The build is unsigned. Windows may show a publisher warning. Apply your normal software verification policy.
- The release has not been tested on a second physical PC. ARM64, 32-bit Windows and Windows 10 are outside the tested target. The optional SFTP worker was loaded without performing a remote file transfer.

## Repeat the checks

See [BUILD-WINDOWS.md](../BUILD-WINDOWS.md) for dependencies and the GUI, CTest, audit and CLI commands. After building, use PowerShell 7 in the project root for the following checks.

```powershell
& work/test-py/Scripts/python.exe work/bench/idle.py work/stage/konsole.exe work/idle.json
& work/installer/Test-Installer.ps1 -Tools work/sdk/ucrt64/bin
& work/test-py/Scripts/python.exe work/windows/glass-test.py work/stage/konsole.exe
```

The graphics checks require an interactive desktop. Keep generated logs, test settings and local profiles outside public bug reports.
