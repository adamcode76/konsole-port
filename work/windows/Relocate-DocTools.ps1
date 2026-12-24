# SPDX-License-Identifier: GPL-2.0-or-later
# Apply to the local build SDK only. MSYS2 ships some XML URLs rooted at /ucrt64.
[CmdletBinding()]
param([Parameter(Mandatory)] [string]$Sdk)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $Sdk).Path
$uri = ([System.Uri]($root + '\share\xml\docbook\')).AbsoluteUri
if (!(Test-Path "$root/share/xml/docbook/xml-dtd-4.5/docbookx.dtd")) { throw 'Install docbook-xml in this SDK' }
foreach ($file in Get-ChildItem -LiteralPath "$root/share/kf6/kdoctools" -File -Recurse) {
    if ($file.Extension -notin '.xml','.dtd','.xsl','.ent') { continue }
    $text = [IO.File]::ReadAllText($file.FullName)
    $next = $text.Replace('"/ucrt64/share/xml/docbook/', '"' + $uri)
    if ($text -cne $next) { [IO.File]::WriteAllText($file.FullName, $next) }
}
