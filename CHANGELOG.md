# Release history

## v27.03.70-win.2

- Added [optional quick startup and standby](README.md#faster-powershell-startup) for PowerShell 7. Existing profiles keep their startup scripts and standby stays off by default.
- Changed the first Windows paint to reduce white flashes while the terminal opens.
- Batched printable ASCII runs and reduced repeated work during terminal redraws. Added a regression test comparing batched and single-character processing.
- Reused live blur surfaces when windows change order and reduced startup work for bundled fonts.

See [test results and limitations](docs/verification.md) and the [rendering benchmarks](docs/performance.md).

## v27.03.70-win.1

First public Windows 11 x64 package, based on KDE Konsole 27.03.70 development revision [6ad9d22](https://invent.kde.org/utilities/konsole/-/commit/6ad9d22b92ce7817e1bdbfabf265b990cff7cf1b).

- Integrated Windows ConPTY sessions, shell discovery, process tracking and activation.
- Packaged the original Qt interface with Breeze Dark, Indigo Night and bundled fonts.
- Added adjustable background transparency and live DirectComposition blur with an overlay compatibility fix.
- Added a per-user installer, portable settings, bundled PowerShell and corresponding source archives.

See [verification](docs/verification.md) for compatibility limits.
