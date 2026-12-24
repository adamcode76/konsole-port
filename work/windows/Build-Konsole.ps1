# SPDX-License-Identifier: GPL-2.0-or-later
# Native PowerShell 7, CMake, Ninja and MinGW-w64 (UCRT64).
[CmdletBinding()]
param(
    [string] $Source = "$PSScriptRoot/../konsole",
    [string] $Sdk = "$PSScriptRoot/../sdk/ucrt64",
    [string] $Build = "$PSScriptRoot/../b",
    [string] $Prefix = "$PSScriptRoot/../install",
    [string] $GuiTests = '',
    [string[]] $Target = @(),
    [int] $Jobs = 10,
    [switch] $NoTests,
    [switch] $NoDocs,
    [switch] $ConfigureOnly,
    [switch] $NoConfigure,
    [switch] $NoInstall,
    [switch] $KeepGoing
)
$ErrorActionPreference = 'Stop'
$Source = [IO.Path]::GetFullPath($Source)
$Sdk = [IO.Path]::GetFullPath($Sdk)
$Build = [IO.Path]::GetFullPath($Build)
$Prefix = [IO.Path]::GetFullPath($Prefix)
$env:PATH = "$Sdk\bin;$Sdk\share\qt6\bin;$env:PATH"
$env:PKG_CONFIG_PATH = "$Sdk\lib\pkgconfig;$Sdk\share\pkgconfig"
$env:CMAKE_PREFIX_PATH = $Sdk
$env:QT_PLUGIN_PATH = "$Sdk\share\qt6\plugins"
$env:QML_IMPORT_PATH = "$Sdk\share\qt6\qml"
$env:LANG = 'en_US.UTF-8'
$env:LC_ALL = 'C'
$cmake = "$Sdk\bin\cmake.exe"
if (-not (Test-Path -LiteralPath $cmake)) { throw "Missing $cmake" }
$options = @(
    '-GNinja', '-Wno-author', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_AUTOGEN_PARALLEL=4',
    '-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG',
    '-DCMAKE_C_FLAGS_RELEASE=-O2 -DNDEBUG',
    '-DCMAKE_SHARED_LINKER_FLAGS=-Wl,--allow-multiple-definition',
    '-DCMAKE_EXE_LINKER_FLAGS=-Wl,--allow-multiple-definition',
    '-DCMAKE_MODULE_LINKER_FLAGS=-Wl,--allow-multiple-definition',
    '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
    "-DCMAKE_PREFIX_PATH=$Sdk", "-DCMAKE_INSTALL_PREFIX=$Prefix",
    '-DKDE_INSTALL_LIBDIR=lib', '-DKDE_INSTALL_QMLDIR=share/qt6/qml',
    '-DKDE_INSTALL_QTPLUGINDIR=share/qt6/plugins',
    '-DKDE_INSTALL_DBUSDIR=share/dbus-1', '-DKDE_INSTALL_MANDIR=share/man',
    '-DKDE_INSTALL_APPDIR=share/applications', '-DKDE_INSTALL_MIMEDIR=share/mime/packages',
    "-DBUILD_TESTING=$(if($NoTests){'OFF'}else{'ON'})",
    "-DCMAKE_DISABLE_FIND_PACKAGE_KF6DocTools=$(if($NoDocs){'ON'}else{'OFF'})",
    '-DUSE_DBUS=OFF', '-DENABLE_PLUGIN_SSHMANAGER=ON', '-DENABLE_PLUGIN_QUICKCOMMANDS=ON'
)
if ($env:KONSOLE_BUILD_PYTHON) { $options += "-DPython3_EXECUTABLE=$env:KONSOLE_BUILD_PYTHON" }
if ($GuiTests) { $options += "-DKONSOLE_WINDOWS_GUI_TESTS_DIR=$([IO.Path]::GetFullPath($GuiTests))" }
if (!$NoConfigure) {
    & $cmake -S $Source -B $Build @options
    if ($LASTEXITCODE) { throw "Configure failed ($LASTEXITCODE)" }
}
if ($ConfigureOnly) { return }
$arguments = @('--build', $Build, '--parallel', $Jobs)
if ($Target.Count) { $arguments += '--target'; $arguments += $Target }
if ($KeepGoing) { $arguments += @('--', '-k', '0') }
& $cmake @arguments
if ($LASTEXITCODE) { throw "Build failed ($LASTEXITCODE)" }
if (!$NoInstall) {
    & $cmake --install $Build
    if ($LASTEXITCODE) { throw "Install failed ($LASTEXITCODE)" }
}
