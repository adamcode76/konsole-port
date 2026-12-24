# Contributing to Konsole Port

Start with the [Windows build guide](BUILD-WINDOWS.md). The patched KDE tree is in [work/konsole](work/konsole). Prefer small changes that keep the original Qt interface, shortcuts and terminal behavior intact. Keep Windows-specific changes inside the appropriate platform guards.

For a bug, describe the Windows build, package type, shell version, steps, expected result and actual result. Strip account names, private paths, tokens, server addresses and terminal history from examples. For a rendering issue, mention display scaling, transparency and whether blur is enabled.

For a pull request, explain the behavior you changed and which checks you ran. Run the affected CTest or GUI tests, and exercise the relevant shell when input, quoting or process handling changes. If editing the Windows patch, keep it aligned with the source tree and the KDE revision in the build guide. Preserve SPDX identifiers, copyright notices and third-party licenses.

Changes specific to this Windows package belong here. General Konsole improvements can also be proposed to [KDE upstream](https://invent.kde.org/utilities/konsole).
