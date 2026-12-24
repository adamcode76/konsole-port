# SPDX-License-Identifier: GPL-2.0-or-later
#requires -Version 7.4
[CmdletBinding()]
param(
    [string]$SourceRoot = (Join-Path $PSScriptRoot '..\konsole'),
    [string]$Tools = (Join-Path $PSScriptRoot '..\sdk\ucrt64\bin')
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# Only a separate fixture can run here. No live shell paths or registration code
# are copied into this private build.
$fixture = Join-Path $PSScriptRoot ('test-run-' + [Guid]::NewGuid().ToString('N'))
$stage = "$fixture\payload"
$destination = "$fixture\Apps\Konsole-Windows"
$desktop = "$fixture\Shared Desktop"
$menu = "$fixture\Start"
$temp = "$fixture\Temp"
$installer = "$fixture\Fixture.exe"
$remover = "$fixture\Simulate removal.exe"
$record = "$fixture\registry.ini"
$workdir = "$fixture\Home"
foreach ($dir in @($stage,"$stage\assets\Ünicode","$stage\shells\pwsh","$stage\empty",
                    $desktop,$menu,$temp,$workdir,$destination,"$fixture\external")) {
    [void][IO.Directory]::CreateDirectory($dir)
}
if ($fixture.Contains('$')) { throw 'Use a fixture path without a dollar sign.' }
Copy-Item -LiteralPath "$PSScriptRoot\Build-Installer.ps1","$PSScriptRoot\Konsole.nsi" -Destination $fixture
@"
!define PARENT_DIR "$fixture\Apps"
!define DESKTOP_DIR "$desktop"
!define START_DIR "$menu"
!define WORKING_DIR "$workdir"
!macro CheckRegistration
!macroend
!macro RegisterApplication
    WriteINIStr "$record" "Software" "Installed" "yes"
!macroend
!macro UnregisterApplication
    Delete "$record"
!macroend
"@ | Set-Content -LiteralPath "$fixture\Environment.nsh" -Encoding utf8BOM
foreach ($path in 'Konsole.nsi','Environment.nsh') {
    if ((Get-Content -Raw -LiteralPath "$fixture\$path") -match 'WriteReg|DeleteReg|\$(DESKTOP|SMPROGRAMS|LOCALAPPDATA|PROFILE)\b') {
        throw "The fixture contains live per-user resources in $path."
    }
}
'Dummy application' | Set-Content -LiteralPath "$stage\konsole.exe"
'Dummy shell' | Set-Content -LiteralPath "$stage\shells\pwsh\pwsh.exe"
'Sample data' | Set-Content -LiteralPath "$stage\assets\Ünicode\file with spaces.txt"
'Currency' | Set-Content -LiteralPath (Join-Path $stage 'assets\Ünicode\cash$p.txt')
'Preserve this link' | Set-Content -LiteralPath "$desktop\Konsole.lnk"
'Unrelated' | Set-Content -LiteralPath "$destination\unrelated"
'Private file' | Set-Content -LiteralPath "$fixture\external\private.txt"
& "$fixture\Build-Installer.ps1" -Payload $stage -Output $installer -SourceRoot $SourceRoot -Tools $Tools

function Assert-Fixture([bool]$Value, [string]$Test) {
    if (-not $Value) { throw "Failed $Test in $fixture" }
    Write-Host "PASS $Test"
}
function Invoke-FixtureBinary([string]$Executable, [string]$Options = '/S') {
    if ($Executable -notin $installer, $remover) { throw 'Refused an executable outside this fixture.' }
    $proc = Start-Process -FilePath $Executable -ArgumentList $Options -WorkingDirectory $fixture -WindowStyle Hidden -PassThru -Wait -Environment @{TEMP=$temp; TMP=$temp}
    return $proc.ExitCode
}
Assert-Fixture ((Invoke-FixtureBinary $installer) -ne 0 -and [IO.File]::Exists("$destination\unrelated")) 'reject an existing unowned folder'
[IO.File]::Delete("$destination\unrelated")
[IO.Directory]::Delete($destination,$false)
Assert-Fixture ((Invoke-FixtureBinary $installer "/S /D=$fixture\elsewhere") -ne 0 -and -not [IO.Directory]::Exists("$fixture\elsewhere")) 'reject a destination override'
Assert-Fixture ((Invoke-FixtureBinary $installer) -eq 0 -and [IO.File]::Exists($record)) 'publish a complete new package'
foreach ($src in (Get-ChildItem -LiteralPath $stage -Recurse -File)) {
    $rel = [IO.Path]::GetRelativePath($stage,$src.FullName)
    Assert-Fixture ((Get-FileHash -LiteralPath "$destination\$rel").Hash -eq (Get-FileHash -LiteralPath $src.FullName).Hash) "payload $rel"
}
Assert-Fixture ([IO.Directory]::Exists("$destination\empty")) 'preserve empty directories'
$shell = New-Object -ComObject WScript.Shell
$link = $shell.CreateShortcut("$desktop\Konsole (Windows).lnk")
Assert-Fixture ($link.TargetPath -eq "$destination\konsole.exe" -and $link.WorkingDirectory -eq $workdir) 'preserve an existing shortcut and choose an alternate'
Assert-Fixture ((Invoke-FixtureBinary $installer) -eq 0 -and @(Get-ChildItem -LiteralPath $desktop).Count -eq 2) 'repeat without duplicate links'
Copy-Item -LiteralPath "$destination\Uninstall.exe" -Destination $remover
$arguments = "/S _?=$destination"
$locked = [IO.File]::Open("$destination\konsole.exe",'Open','Read','Read')
try {
    Assert-Fixture ((Invoke-FixtureBinary $remover $arguments) -ne 0 -and [IO.File]::Exists("$destination\konsole.exe")) 'refuse removal with files in use'
} finally {
    $locked.Dispose()
}
[IO.Directory]::Delete("$destination\empty",$false)
[void](New-Item -Path "$destination\empty" -ItemType Junction -Target "$fixture\external")
Assert-Fixture ((Invoke-FixtureBinary $remover $arguments) -ne 0 -and [IO.File]::Exists("$destination\konsole.exe")) 'refuse a substituted junction'
[IO.Directory]::Delete("$destination\empty",$false)
[void][IO.Directory]::CreateDirectory("$destination\empty")
$replacement = $shell.CreateShortcut("$menu\Konsole.lnk")
$replacement.TargetPath = "$fixture\external\private.txt"
$replacement.Save()
'Profile' | Set-Content -LiteralPath "$destination\assets\private.profile"
Assert-Fixture ((Invoke-FixtureBinary $remover $arguments) -eq 0 -and -not [IO.File]::Exists($record)) 'unregister and remove the package'
Assert-Fixture (-not [IO.File]::Exists("$desktop\Konsole (Windows).lnk") -and
                (Get-Content -LiteralPath "$desktop\Konsole.lnk") -eq 'Preserve this link' -and
                $shell.CreateShortcut("$menu\Konsole.lnk").TargetPath -eq "$fixture\external\private.txt") 'preserve unrelated and retargeted shortcuts'
$remaining = @(Get-ChildItem -LiteralPath $destination -File -Force -Recurse)
Assert-Fixture ($remaining.Count -eq 1 -and $remaining[0].Name -eq 'private.profile') 'leave the added profile and no owned files'
Assert-Fixture ([IO.File]::Exists("$fixture\external\private.txt")) 'leave external files intact'
Write-Host "Fixture completed in $fixture"
