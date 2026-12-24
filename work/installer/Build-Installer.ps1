# SPDX-License-Identifier: GPL-2.0-or-later
#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$Payload,
    [Parameter(Mandatory)] [string]$Output,
    [ValidatePattern('^[0-9]{1,5}\.[0-9]{1,5}\.[0-9]{1,5}$')] [string]$Version = '27.03.70',
    [string]$SourceRoot = (Join-Path $PSScriptRoot '..\konsole'),
    [string]$Tools = (Join-Path $PSScriptRoot '..\sdk\ucrt64\bin'),
    [string]$Icon
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$payloadDir = (Get-Item -LiteralPath $Payload -Force).FullName.TrimEnd('\')
$outputFile = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
$bin = (Get-Item -LiteralPath $Tools).FullName
$compiler = (Get-Item -LiteralPath (Join-Path $bin 'makensis.exe')).FullName
$numbers = [int[]]$Version.Split('.')
if (($numbers | Measure-Object -Maximum).Maximum -gt 65535) { throw 'Invalid Windows file version.' }
if (-not [IO.File]::Exists("$payloadDir\konsole.exe")) { throw "Missing $payloadDir\konsole.exe" }
if (-not $outputFile.EndsWith('.exe', [StringComparison]::OrdinalIgnoreCase) -or
    $outputFile.StartsWith("$payloadDir\", [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Use an .exe output path outside the payload directory.'
}
if ($payloadDir.Contains('${') -or $outputFile.Contains('${')) { throw 'NSIS preprocessor expressions are not allowed in build paths.' }

# Every installed file gets a literal deletion instruction in the uninstaller.
# Build inputs, not a writable runtime manifest, are the source of this list.
$entries = [Collections.Generic.List[string]]::new()
$directories = [Collections.Generic.List[string]]::new()
$queue = [Collections.Generic.Queue[string]]::new()
$queue.Enqueue('')
$bytes = [long]0
$maxRelative = 0
$id = [Security.Cryptography.IncrementalHash]::CreateHash([Security.Cryptography.HashAlgorithmName]::SHA256)
$id.AppendData([Text.Encoding]::UTF8.GetBytes("Konsole-Windows-v1|$Version|"))
while ($queue.Count) {
    $relative = $queue.Dequeue()
    $current = [IO.DirectoryInfo]::new((Join-Path $payloadDir $relative))
    if ($current.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Reparse point in payload $current" }
    $directories.Add($relative)
    foreach ($item in $current.EnumerateFileSystemInfos()) {
        $path = [IO.Path]::GetRelativePath($payloadDir, $item.FullName)
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Reparse point in payload $path" }
        if ($path -in 'Uninstall.exe', 'konsole-install.ini' -or $path.Contains('${') -or
            $path -match '(^|\\)\.\.(\\|$)|[\x00-\x1f"\*\?:]' -or $item.Name.EndsWith('.') -or $item.Name.EndsWith(' ')) {
            throw "Reserved or unsafe payload name '$path'."
        }
        $maxRelative = [Math]::Max($maxRelative, $path.Length)
        if ($item.Attributes -band [IO.FileAttributes]::Directory) {
            $queue.Enqueue($path)
        } else {
            $bytes += $item.Length
            $entries.Add($path)
        }
    }
}
$entries.Sort([StringComparer]::OrdinalIgnoreCase)
$directories.Sort([StringComparer]::OrdinalIgnoreCase)
if ($bytes -gt 2000MB) { throw 'Payload exceeds the single-file NSIS size limit.' }
$spaceKiB = [Math]::Ceiling($bytes / 1KB) + 256
$temporary = Join-Path $PSScriptRoot ('build-' + [Guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($temporary)
[void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($outputFile))
$oldPath = $env:PATH
$oldNsisDir = $env:NSISDIR
try {
    $env:PATH = "$bin;$oldPath"
    $share = [IO.Path]::GetFullPath((Join-Path $bin '..\share\nsis'))
    if (Test-Path -LiteralPath "$share\Include\MUI2.nsh") { $env:NSISDIR = $share }
    if ($Icon) {
        Copy-Item -LiteralPath $Icon -Destination "$temporary\konsole.ico"
    } else {
        $images = foreach ($size in 16,22,32,48,64,128) {
            (Get-Item -LiteralPath (Join-Path $SourceRoot "data\icons\$size-apps-utilities-terminal.png")).FullName
        }
        & "$bin\icotool.exe" -c -o "$temporary\konsole.ico" @images
        if ($LASTEXITCODE -ne 0) { throw "icotool.exe failed with exit code $LASTEXITCODE" }
    }
    $install = [Text.StringBuilder]::new()
    $remove = [Text.StringBuilder]::new()
    $check = [Text.StringBuilder]::new()
    foreach ($directory in $directories) {
        $suffix = if ($directory) { '\' + $directory.Replace('$', '$$') } else { '' }
        [void]$install.AppendLine(('SetOutPath "$Root{0}"' -f $suffix))
        [void]$check.AppendLine(('StrCpy $0 "$Root{0}"' -f $suffix))
        [void]$check.AppendLine('Call un.GuardDirectory')
    }
    $lastDir = $null
    foreach ($entry in $entries) {
        $src = Join-Path $payloadDir $entry
        $folder = [IO.Path]::GetDirectoryName($entry)
        if ($folder -cne $lastDir) {
            $suffix = if ($folder) { '\' + $folder.Replace('$', '$$') } else { '' }
            [void]$install.AppendLine(('SetOutPath "$Root{0}"' -f $suffix))
            $lastDir = $folder
        }
        [void]$install.AppendLine(('File "{0}"' -f $src))
        [void]$remove.AppendLine(('Delete "$Root\{0}"' -f $entry.Replace('$', '$$')))
        $id.AppendData([Text.Encoding]::UTF8.GetBytes("$entry$([char]0)"))
        $stream = [IO.File]::OpenRead($src)
        try { $id.AppendData([Security.Cryptography.SHA256]::HashData($stream)) }
        finally { $stream.Dispose() }
    }
    $manifest = [Convert]::ToHexString($id.GetHashAndReset())
    $directories.Reverse()
    $rmdir = foreach ($directory in $directories) {
        if ($directory) { 'RMDir "$Root\{0}"' -f $directory.Replace('$', '$$') }
    }
    $versionResource = ($numbers -join '.') + '.0'
    @(
        '!define VERSION "' + $Version + '"'
        '!define VERSION_RESOURCE "' + $versionResource + '"'
        '!define MANIFEST_ID "' + $manifest + '"'
        '!define OUTPUT "' + $outputFile + '"'
        '!define SPACE_KIB ' + $spaceKiB
        '!define LONGEST_RELATIVE ' + $maxRelative
    ) | Set-Content -LiteralPath "$temporary\Package.nsh" -Encoding utf8BOM
    $install.ToString() | Set-Content -LiteralPath "$temporary\Extract.nsh" -Encoding utf8BOM
    $remove.ToString() | Set-Content -LiteralPath "$temporary\RemoveFiles.nsh" -Encoding utf8BOM
    $check.ToString() | Set-Content -LiteralPath "$temporary\Guards.nsh" -Encoding utf8BOM
    Set-Content -LiteralPath "$temporary\RemoveDirs.nsh" -Value $rmdir -Encoding utf8BOM
    foreach ($source in 'Konsole.nsi','Environment.nsh') {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot $source) -Destination $temporary
    }
    Write-Host "Packing $($entries.Count) files ($bytes bytes) for Windows 11 x64. Payload ID $manifest"
    & $compiler /V3 /WX /NOCONFIG "$temporary\Konsole.nsi"
    if ($LASTEXITCODE -ne 0) { throw "makensis.exe failed with exit code $LASTEXITCODE" }
    Get-FileHash -LiteralPath $outputFile -Algorithm SHA256
} finally {
    $env:PATH = $oldPath
    $env:NSISDIR = $oldNsisDir
    $id.Dispose()
    foreach ($name in 'konsole.ico','Package.nsh','Extract.nsh','RemoveFiles.nsh','RemoveDirs.nsh','Guards.nsh','Konsole.nsi','Environment.nsh') {
        [IO.File]::Delete((Join-Path $temporary $name))
    }
    [IO.Directory]::Delete($temporary, $false)
}
