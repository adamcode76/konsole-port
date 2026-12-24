# SPDX-License-Identifier: GPL-2.0-or-later
#requires -Version 7.2
param([string]$Work = "$PSScriptRoot/..")
$ErrorActionPreference = 'Stop'
$Work = [IO.Path]::GetFullPath($Work)
$downloads = Join-Path $Work 'downloads'
New-Item -ItemType Directory -Path $downloads -Force | Out-Null
function Get-VerifiedArchive([string]$Uri, [string]$Name, [string]$Sha) {
    $out = Join-Path $downloads $Name
    if (!(Test-Path -LiteralPath $out)) {
        Invoke-WebRequest -Uri $Uri -OutFile $out
    }
    if ((Get-FileHash -LiteralPath $out -Algorithm SHA256).Hash -ne $Sha) {
        throw "Hash mismatch for $Name"
    }
    return $out
}
$ps7 = Get-VerifiedArchive 'https://github.com/PowerShell/PowerShell/releases/download/v7.7.1/PowerShell-7.7.1-win-x64.zip' 'PowerShell-7.7.1-win-x64.zip' '8F4C3878C8DA9A5A599C23294FD585AB3C4269A4EC140CF18B7904CDCA132A48'
if (!(Test-Path -LiteralPath "$Work/shells/pwsh/pwsh.exe")) {
    [IO.Compression.ZipFile]::ExtractToDirectory($ps7,"$Work/shells/pwsh")
}
$meta = Get-Content -LiteralPath "$Work/conpty-redist/provenance.json" -Raw | ConvertFrom-Json
$archive = Get-VerifiedArchive $meta.archive.url $meta.archive.name $meta.archive.sha256
$package = [IO.Compression.ZipFile]::OpenRead($archive)
try {
    foreach ($file in $meta.files) {
        if ($file.name -notin 'conpty.dll','OpenConsole.exe') { continue }
        $out = Join-Path "$Work/conpty-redist" $file.name
        if (!(Test-Path -LiteralPath $out)) {
            [IO.Compression.ZipFileExtensions]::ExtractToFile($package.GetEntry($file.source),$out)
        }
        if ((Get-FileHash -LiteralPath $out).Hash -ne $file.sha256) { throw "Invalid $out" }
    }
} finally {
    $package.Dispose()
}
if (!(Test-Path -LiteralPath "$Work/bundle-audit/kio-extras/sftp/CMakeLists.txt")) {
    tar.exe -xzf "$Work/bundle-audit/kio-extras-21309c7.tar.gz" -C "$Work/bundle-audit"
    if ($LASTEXITCODE) { throw 'KIO Extras extraction failed' }
}
