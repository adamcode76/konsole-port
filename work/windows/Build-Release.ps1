# SPDX-License-Identifier: GPL-2.0-or-later
#requires -Version 7.2
param(
    [string]$Sdk="$PSScriptRoot/../sdk/ucrt64",
    [string]$Python="$PSScriptRoot/../test-py/Scripts/python.exe",
    [string]$QtCore="$PSScriptRoot/../qt-portable/Qt6Core.dll",
    [int]$Jobs=9
)
$ErrorActionPreference = 'Stop'
$w = [IO.Path]::GetFullPath("$PSScriptRoot/..")
$Sdk=(Resolve-Path -LiteralPath $Sdk).Path
$env:KONSOLE_BUILD_PYTHON=(Resolve-Path -LiteralPath $Python).Path
$QtCore=(Resolve-Path -LiteralPath $QtCore).Path
$out=[IO.Path]::GetFullPath("$w/../outputs")
New-Item -ItemType Directory -Force $out | Out-Null
if ((Test-Path "$w/stage") -or (Test-Path "$out/Konsole-Portable")) {
    throw 'Use a fresh stage and portable destination. Existing files are preserved.'
}
& "$PSScriptRoot/Get-Assets.ps1"
$env:PATH="$Sdk\bin;$Sdk\share\qt6\bin;$env:PATH"
$env:CMAKE_PREFIX_PATH=$Sdk
& "$PSScriptRoot/Build-Konsole.ps1" -Sdk $Sdk -Jobs $Jobs -GuiTests "$w/gui-tests"
& cmake.exe -S "$w/sftp" -B "$w/sftp/b" -GNinja "-DPython3_EXECUTABLE=$env:KONSOLE_BUILD_PYTHON" "-DQT_MKSPECS_DIR=$Sdk/share/qt6/mkspecs" -DCMAKE_BUILD_TYPE=Release '-DCMAKE_MODULE_LINKER_FLAGS=-Wl,--allow-multiple-definition'
if ($LASTEXITCODE) { throw 'KIO SFTP configuration failed' }
& cmake.exe --build "$w/sftp/b" --parallel $Jobs
if ($LASTEXITCODE) { throw 'KIO SFTP build failed' }
& $env:KONSOLE_BUILD_PYTHON "$PSScriptRoot/stage.py" --sdk $Sdk --install "$w/install" --dest "$w/stage" --portable-core $QtCore
if ($LASTEXITCODE) { throw 'Runtime staging failed' }
& "$w/compliance/Build-Notices.ps1" -Stage "$w/stage" -Python $env:KONSOLE_BUILD_PYTHON
Copy-Item "$w/compliance/notices/*" "$w/stage" -Recurse -Force
Copy-Item "$w/compliance/Konsole-Dependency-Sources.zip" $out -Force
& "$w/installer/Build-Installer.ps1" -Payload "$w/stage" -Output "$out/Konsole-27.03.70-Windows-x64-Setup.exe" -Tools "$Sdk/bin"
& robocopy.exe "$w/stage" "$out/Konsole-Portable" /E /MT:10 /R:2 /W:1 /NFL /NDL /NP /NJH /NJS
if ($LASTEXITCODE -gt 7) { throw 'Copy failed' }
New-Item -ItemType File "$out/Konsole-Portable/konsole.portable" | Out-Null
Push-Location $out
try {
    & "$env:ProgramFiles/7-Zip/7z.exe" a -tzip -mx=5 -mmt=6 Konsole-27.03.70-Windows-x64-Portable.zip Konsole-Portable
    if ($LASTEXITCODE) { throw 'Portable compression failed' }
} finally { Pop-Location }
