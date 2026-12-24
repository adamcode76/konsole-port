# SPDX-License-Identifier: GPL-2.0-or-later
[CmdletBinding()]
param([string] $Work = "$PSScriptRoot/..", [string] $Build = 'b')
$ErrorActionPreference = 'Stop'
$Work = [IO.Path]::GetFullPath($Work)
$dest = Join-Path $Work 'stage'
$bin = Join-Path $Work "$Build/bin"
foreach ($relative in 'plugins/kf6/parts','plugins/konsoleplugins','shells/bin','data/knotifications6') {
    New-Item -ItemType Directory -Path (Join-Path $dest $relative) -Force | Out-Null
}
foreach ($name in 'libkonsoleprivate.dll','libkonsoleapp.dll','konsole.exe','konsole_conpty_clear.exe') {
    Copy-Item -LiteralPath "$bin/$name" -Destination $dest -Force
}
Copy-Item -LiteralPath "$bin/opencode.exe" -Destination "$dest/shells/bin" -Force
Copy-Item -LiteralPath "$bin/konsolepart.dll" -Destination "$dest/plugins/kf6/parts" -Force
Copy-Item "$bin/konsoleplugins/*.dll" -Destination "$dest/plugins/konsoleplugins" -Force
Copy-Item -LiteralPath "$Work/konsole/desktop/konsole.notifyrc" -Destination "$dest/data/knotifications6" -Force
if (Test-Path "$Work/qt-portable/Qt6Core.dll") {
    Copy-Item -LiteralPath "$Work/qt-portable/Qt6Core.dll" -Destination $dest -Force
}
Push-Location $Work
try {
    & "$Work/test-py/Scripts/python.exe" -c "import sys;sys.path.insert(0,'windows');from stage import *;d=Path('stage');dependencies(d,Path('fast/ucrt64'),[i for i in d.rglob('*konsole*') if i.is_file()])"
    if ($LASTEXITCODE) { throw 'Failed dependency check.' }
} finally { Pop-Location }
