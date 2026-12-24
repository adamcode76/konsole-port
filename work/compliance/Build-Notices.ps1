# SPDX-License-Identifier: GPL-2.0-or-later
# Run after staging the release. Generates files only under this script's directory.
[CmdletBinding()]
param(
    [string] $Stage = "$PSScriptRoot/../stage",
    [string] $Python = "",
    [switch] $Offline,
    [switch] $ReuseCatalog,
    [switch] $RuntimeOnly
)
$ErrorActionPreference = 'Stop'
if (!$Python) {
    $Python = @("$PSScriptRoot/../test-py/Scripts/python.exe", "$PSScriptRoot/../fast/ucrt64/bin/python.exe", "python.exe") |
        Where-Object { $_ -eq "python.exe" -or (Test-Path -LiteralPath $_) } | Select-Object -First 1
}
$before = $env:KONSOLE_STAGE
$env:KONSOLE_STAGE = [IO.Path]::GetFullPath($Stage)
try {
    if (!$ReuseCatalog) {
        & node.exe "$PSScriptRoot/catalog.mjs"
        if ($LASTEXITCODE) { throw "Cannot index the MSYS2 catalog." }
        & $Python "$PSScriptRoot/index-binaries.py"
        if ($LASTEXITCODE) { throw "Binary package validation failed." }
    }
    $inventoryArgs = @()
    if ($RuntimeOnly) { $inventoryArgs += '--runtime-only' }
    & $Python "$PSScriptRoot/inventory.py" @inventoryArgs
    if ($LASTEXITCODE) { throw "Review reports/inventory.json for files without an origin." }
    $fetchArgs = @()
    if ($Offline) { $fetchArgs += '--offline' }
    & node.exe "$PSScriptRoot/fetch-sources.mjs" @fetchArgs
    if ($LASTEXITCODE) { throw "Source retrieval or signature verification failed." }
    & $Python "$PSScriptRoot/prepare-sources.py"
    if ($LASTEXITCODE) { throw "Source archive or recipe verification failed." }
    & $Python "$PSScriptRoot/publish.py"
    if ($LASTEXITCODE) { throw "Notice or source assembly failed." }
} finally {
    $env:KONSOLE_STAGE = $before
}
