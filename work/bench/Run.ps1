# SPDX-License-Identifier: GPL-2.0-or-later
# Run with PowerShell 7 and the same UCRT64 SDK as your Konsole build.
[CmdletBinding()]
param(
    [string] $Sdk = "$PSScriptRoot/../sdk/ucrt64",
    [string] $Source = "$PSScriptRoot/../konsole",
    [string] $Build = "$PSScriptRoot/../b",
    [string] $Data = "$PSScriptRoot/..",
    [string] $ConptyBin = '',
    [string] $Runtime = '',
    [ValidatePattern('^[a-zA-Z0-9_-]+$')]
    [string] $Label = 'local',
    [ValidateSet('directLatency','synchronizedUpdates','streaming','backgroundStreaming','throughput','scrollPaint','echoLatency','lifecycle')]
    [string] $Only,
    [ValidateRange(1, 30)]
    [int] $Runs = 1,
    [switch] $Quick,
    [switch] $SkipPty,
    [switch] $BuildOnly
)
$ErrorActionPreference = 'Stop'
$Sdk = [IO.Path]::GetFullPath($Sdk)
$Source = [IO.Path]::GetFullPath($Source)
$Build = [IO.Path]::GetFullPath($Build)
if ($Data) { $Data = [IO.Path]::GetFullPath($Data) }
if ($ConptyBin) { $ConptyBin = [IO.Path]::GetFullPath($ConptyBin) }
if ($Runtime) { $Runtime = [IO.Path]::GetFullPath($Runtime) }
$cmake = Join-Path $Sdk 'bin/cmake.exe'
$bin = Join-Path $PSScriptRoot "out/$Label"
$results = Join-Path $PSScriptRoot 'results'
$buildEnv = @('PATH','PKG_CONFIG_PATH','CMAKE_PREFIX_PATH','QT_PLUGIN_PATH','QML_IMPORT_PATH','QT_QPA_PLATFORM','QT_STYLE_OVERRIDE')
$previous = @{}
foreach ($variable in $buildEnv) {
    $previous[$variable] = [Environment]::GetEnvironmentVariable($variable, 'Process')
}
try {
    $env:PATH = "$Sdk\bin;$Sdk\share\qt6\bin;$env:PATH"
    $env:PKG_CONFIG_PATH = "$Sdk\lib\pkgconfig;$Sdk\share\pkgconfig"
    $env:CMAKE_PREFIX_PATH = $Sdk
    $env:QT_PLUGIN_PATH = "$Sdk\share\qt6\plugins"
    $env:QML_IMPORT_PATH = "$Sdk\share\qt6\qml"
    $env:QT_QPA_PLATFORM = 'windows'
    $env:QT_STYLE_OVERRIDE = 'Breeze'
    & $cmake -G Ninja -S $PSScriptRoot -B $bin '-DCMAKE_BUILD_TYPE=Release' '-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG' '-DCMAKE_EXE_LINKER_FLAGS=-Wl,--allow-multiple-definition' "-DCMAKE_PREFIX_PATH=$Sdk" "-DKONSOLE_SOURCE=$Source" "-DKONSOLE_BUILD=$Build" "-DKONSOLE_DATA=$Data" "-DCONPTY_BIN=$ConptyBin"
    if ($LASTEXITCODE) { throw "CMake configure failed ($LASTEXITCODE)" }
    & $cmake --build $bin --parallel 2
    if ($LASTEXITCODE) { throw "CMake build failed ($LASTEXITCODE)" }
    if ($BuildOnly) { return }
    if (!$Runtime) {
        $dlls = @(Get-ChildItem -LiteralPath $Build -Recurse -File -Filter '*konsoleprivate*.dll')
        if ($dlls.Count -ne 1) { throw "Expected a single Konsole private DLL below $Build" }
        $Runtime = $dlls[0].DirectoryName
    }
    $runtimeDlls = @(Get-ChildItem -LiteralPath $Runtime -File -Filter '*konsoleprivate*.dll')
    if ($runtimeDlls.Count -ne 1) { throw "Expected a single Konsole private DLL at $Runtime" }
    $dllSha = (Get-FileHash -Algorithm SHA256 -LiteralPath $runtimeDlls[0].FullName).Hash
    $env:PATH = "$Runtime;$env:PATH"
    New-Item -Force -ItemType Directory -Path $results | Out-Null
    $runArgs = @('--label', $Label)
    if ($Quick) { $runArgs += '--quick' }
    if ($SkipPty) { $runArgs += '--skip-pty' }
    if ($Only) { $runArgs += @('--only', $Only) }
    $succeeded = $true
    for ($i = 1; $i -le $Runs; $i++) {
        $date = Get-Date -AsUTC -Format 'yyyyMMddTHHmmssfffZ'
        $basename = "$Label-$date-$i"
        $output = Join-Path $results "$basename.json"
        $relative = "../../results/$basename.json"
        $log = Join-Path $results "$basename.log"
        $argsForRun = $runArgs + @('--out', $relative)
        $process = Start-Process -FilePath "$bin/konsole-bench.exe" -ArgumentList $argsForRun -WorkingDirectory $bin -WindowStyle Hidden -PassThru -RedirectStandardError $log -RedirectStandardOutput "$results/$basename.stdout"
        if (!$process.WaitForExit(120000)) {
            $process.Kill($true)
            throw "Benchmark timed out after 120 seconds. See $log"
        }
        if (!(Test-Path -LiteralPath $output)) {
            throw "Benchmark startup failed ($($process.ExitCode)). See $log"
        }
        $report = Get-Content -Raw -LiteralPath $output | ConvertFrom-Json -AsHashtable
        $report['privateDllSha256'] = $dllSha
        $report['exitCode'] = $process.ExitCode
        if ($ConptyBin) {
            $report['conptySha256'] = (Get-FileHash -Algorithm SHA256 -LiteralPath "$bin/conpty.dll").Hash
            $report['openConsoleSha256'] = (Get-FileHash -Algorithm SHA256 -LiteralPath "$bin/OpenConsole.exe").Hash
        }
        $report | ConvertTo-Json -Depth 16 | Set-Content -LiteralPath $output -Encoding utf8NoBOM
        Write-Output "Report = $output"
        if (!$report.completed -or $process.ExitCode) {
            $succeeded = $false
            Write-Warning "Benchmark exited with $($process.ExitCode). See $log"
            Get-Content -LiteralPath $log -Tail 20
        }
    }
    if (!$succeeded) { throw 'One or more benchmark runs failed.' }
} finally {
    foreach ($variable in $buildEnv) {
        [Environment]::SetEnvironmentVariable($variable, $previous[$variable], 'Process')
    }
}
