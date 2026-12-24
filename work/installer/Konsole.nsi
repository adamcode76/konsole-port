; -*- coding: utf-8 -*-
; SPDX-License-Identifier: GPL-2.0-or-later
Unicode true
!ifndef NSIS_AMD64
    !error "Use 64-bit NSIS from the MSYS2 UCRT64 package."
!endif
!include "Package.nsh"
!include "Environment.nsh"
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "Win\COM.nsh"
!define TARGET "${PARENT_DIR}\Konsole-Windows"
!define RECORD "konsole-install.ini"

Name "Konsole ${VERSION}"
OutFile "${OUTPUT}"
InstallDir "${TARGET}"
RequestExecutionLevel user
ManifestSupportedOS all
ManifestDPIAware true
SetCompressor /SOLID zlib
SetDatablockOptimize on
AllowSkipFiles off
CRCCheck force
BrandingText "Konsole ${VERSION}   |   Local Windows build"
VIProductVersion "${VERSION_RESOURCE}"
VIAddVersionKey "ProductName" "Konsole"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "Konsole for Windows 11 x64 Setup"
VIAddVersionKey "LegalCopyright" "© 1997–2026 The Konsole Developers and contributors"
VIAddVersionKey "Comments" "Modified local build from KDE sources"

!define MUI_ICON "konsole.ico"
!define MUI_UNICON "konsole.ico"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "Install Konsole"
!define MUI_WELCOMEPAGE_TEXT "This is a locally modified Windows 11 x64 build of KDE Konsole ${VERSION}.$\r$\n$\r$\nSetup installs Konsole for your account in$\r$\n$INSTDIR$\r$\n$\r$\nYour default terminal and system settings stay unchanged."
!insertmacro MUI_PAGE_WELCOME
!define MUI_COMPONENTSPAGE_NODESC
!define MUI_COMPONENTSPAGE_TEXT_TOP "Choose where to add shortcuts to Konsole."
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_FUNCTION LaunchKonsole
!define MUI_FINISHPAGE_RUN_TEXT "Open Konsole"
!insertmacro MUI_PAGE_FINISH
!define MUI_UNCONFIRMPAGE_TEXT_TOP "This removes Konsole from $INSTDIR and leaves your personal profiles and settings in place. Close Konsole and any bundled PowerShell sessions first."
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_UNPAGE_FINISH
!insertmacro MUI_LANGUAGE "English"

Var Root
Var Shortcut
Var Folder
Var Index
Var Owned
Var Key
Var Installed

!macro Fail message
    MessageBox MB_OK|MB_ICONSTOP "${message}" /SD IDOK
    SetErrorLevel 2
    Abort
!macroend

!macro SetupContext
    SetShellVarContext current
    SetRegView 64
    ; The install and uninstall roots are fixed, even when /D or _?= is supplied.
    ${If} $INSTDIR != "${TARGET}"
        !insertmacro Fail "This per-user installer uses the fixed location ${TARGET}."
    ${EndIf}
    System::Call 'kernel32::CreateMutexW(p 0, i 0, w "Local\Konsole-Windows-Setup-C0CFA82E") p.r0 ?e'
    Pop $1
    ${If} $0 P= 0
    ${OrIf} $1 = 183
        !insertmacro Fail "Close the other Konsole installer or uninstaller first."
    ${EndIf}
    System::Call 'kernel32::GetFileAttributesW(w "${PARENT_DIR}") i.r0'
    ${If} $0 != -1
        IntOp $0 $0 & 0x400
        ${If} $0 != 0
            !insertmacro Fail "The installation parent is a reparse point. Setup cannot safely continue."
        ${EndIf}
    ${EndIf}
!macroend

Function .onInit
    ${IfNot} ${AtLeastWin11}
        !insertmacro Fail "This build requires Windows 11 x64."
    ${EndIf}
    !insertmacro SetupContext
    !insertmacro CheckRegistration
    StrLen $0 $INSTDIR
    IntOp $0 $0 + ${LONGEST_RELATIVE}
    ${If} $0 > 257
        !insertmacro Fail "The installation path is too long. Extract the portable build to a shorter directory."
    ${EndIf}
    StrCpy $Installed 0
    System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR") i.r0'
    ${If} $0 != -1
        IntOp $0 $0 & 0x400
        ${If} $0 != 0
            !insertmacro Fail "The installation folder is a reparse point. Nothing has been changed."
        ${EndIf}
        ReadINIStr $0 "$INSTDIR\${RECORD}" "Package" "Id"
        ${If} $0 == "${MANIFEST_ID}"
        ${AndIf} ${FileExists} "$INSTDIR\konsole.exe"
        ${AndIf} ${FileExists} "$INSTDIR\Uninstall.exe"
            StrCpy $Installed 1
        ${Else}
            !insertmacro Fail "The folder $INSTDIR is already in use. Remove the previous build in Windows Settings or move the existing folder before continuing."
        ${EndIf}
    ${EndIf}
FunctionEnd

Function LaunchKonsole
    SetOutPath "${WORKING_DIR}"
    Exec '"$INSTDIR\konsole.exe"'
FunctionEnd

; Resolve a bounded, numeric shortcut choice against known shell directories.
; A changed .lnk is never removed simply because the stored name matches.
!macro ShortcutMethods prefix
Function ${prefix}SetShortcutName
    IntOp $Index $Index + 0
    ${If} $Index = 0
        StrCpy $Shortcut "$Folder\Konsole.lnk"
    ${ElseIf} $Index = 1
        StrCpy $Shortcut "$Folder\Konsole (Windows).lnk"
    ${Else}
        StrCpy $Shortcut "$Folder\Konsole (Windows $Index).lnk"
    ${EndIf}
FunctionEnd

Function ${prefix}FindShortcut
    StrCpy $Owned 0
    ReadINIStr $Index "$INSTDIR\${RECORD}" "Shortcuts" "$Key"
    ${If} $Index == ""
        Return
    ${EndIf}
    Call ${prefix}SetShortcutName
    IfFileExists "$Shortcut" 0 done
    !insertmacro ComHlpr_CreateInProcInstance ${CLSID_ShellLink} ${IID_IShellLink} r0 ""
    ${If} $0 P<> 0
        ${IUnknown::QueryInterface} $0 '("${IID_IPersistFile}",.r1)'
        ${If} $1 P<> 0
            ${IPersistFile::Load} $1 '("$Shortcut", 0).r2'
            ${If} $2 = 0
                ${IShellLink::GetPath} $0 '(.r3, ${NSIS_MAX_STRLEN}, 0, 4).r2'
                ${If} $2 = 0
                ${AndIf} $3 == "$INSTDIR\konsole.exe"
                    ${IShellLink::GetArguments} $0 '(.r3, ${NSIS_MAX_STRLEN}).r2'
                    ${If} $2 = 0
                    ${AndIf} $3 == ""
                        StrCpy $Owned 1
                    ${EndIf}
                ${EndIf}
            ${EndIf}
            ${IUnknown::Release} $1 ""
        ${EndIf}
        ${IUnknown::Release} $0 ""
    ${EndIf}
done:
FunctionEnd
!macroend
!insertmacro ShortcutMethods ""
!insertmacro ShortcutMethods "un."

Function AddShortcut
    Call FindShortcut
    ${If} $Owned = 1
        Return
    ${EndIf}
    StrCpy $Index 0
    ${Do}
        Call SetShortcutName
        System::Call 'kernel32::GetFileAttributesW(w "$Shortcut") i.r0'
        ${If} $0 = -1
            ${ExitDo}
        ${EndIf}
        IntOp $Index $Index + 1
        ${If} $Index > 99
            !insertmacro Fail "Konsole was installed, but no free shortcut name was available in $Folder."
        ${EndIf}
    ${Loop}
    ClearErrors
    SetOutPath "${WORKING_DIR}"
    CreateShortcut "$Shortcut" "$INSTDIR\konsole.exe" "" "$INSTDIR\konsole.exe" 0 SW_SHOWNORMAL "" "Konsole"
    ${If} ${Errors}
        !insertmacro Fail "Konsole was installed, but Windows could not create $Shortcut."
    ${EndIf}
    WriteINIStr "$INSTDIR\${RECORD}" "Shortcuts" "$Key" "$Index"
    ${If} ${Errors}
        Delete "$Shortcut"
        !insertmacro Fail "Konsole could not record shortcut ownership."
    ${EndIf}
FunctionEnd

Section "Konsole" Core
    SectionIn RO
    ${If} $Installed = 0
        ; Extract alongside the destination, then publish the complete directory
        ; in one rename. Never merge executable files into a pre-existing tree.
        ClearErrors
        CreateDirectory "${PARENT_DIR}"
        GetTempFileName $0 "${PARENT_DIR}"
        ${If} ${Errors}
            !insertmacro Fail "Cannot create a staging folder in ${PARENT_DIR}."
        ${EndIf}
        Delete "$0"
        System::Call 'kernel32::CreateDirectoryW(w r0, p 0) i.r1'
        ${If} $1 = 0
            !insertmacro Fail "Cannot create the temporary installation folder."
        ${EndIf}
        StrCpy $Root $0
        ClearErrors
        !include "Extract.nsh"
        WriteUninstaller "$Root\Uninstall.exe"
        WriteINIStr "$Root\${RECORD}" "Package" "Id" "${MANIFEST_ID}"
        ${If} ${Errors}
            !insertmacro Fail "Konsole could not be fully extracted."
        ${EndIf}
        SetOutPath "${PARENT_DIR}"
        Rename "$Root" "$INSTDIR"
        ${If} ${Errors}
            !insertmacro Fail "Setup could not finish creating $INSTDIR."
        ${EndIf}
        StrCpy $Root ""
    ${EndIf}
    !insertmacro RegisterApplication
SectionEnd

Section "Desktop shortcut" DesktopLink
    StrCpy $Folder "${DESKTOP_DIR}"
    StrCpy $Key "Desktop"
    Call AddShortcut
SectionEnd

Section "Start menu shortcut" StartLink
    StrCpy $Folder "${START_DIR}"
    StrCpy $Key "StartMenu"
    Call AddShortcut
SectionEnd

Function .onInstFailed
    ${If} $Root != ""
        SetOutPath "${PARENT_DIR}"
        !include "RemoveFiles.nsh"
        !include "RemoveDirs.nsh"
        Delete "$Root\Uninstall.exe"
        Delete "$Root\${RECORD}"
        RMDir "$Root"
    ${EndIf}
FunctionEnd

Function un.GuardDirectory
    System::Call 'kernel32::GetFileAttributesW(w r0) i.r1'
    ${If} $1 != -1
        IntOp $1 $1 & 0x400
        ${If} $1 != 0
            !insertmacro Fail "A link or junction was found at $0. Restore the original folder before uninstalling."
        ${EndIf}
    ${EndIf}
FunctionEnd

Function un.onInit
    !insertmacro SetupContext
    StrCpy $Root "$INSTDIR"
    ReadINIStr $0 "$Root\${RECORD}" "Package" "Id"
    ${If} $0 != "${MANIFEST_ID}"
        !insertmacro Fail "This uninstaller does not match the installed copy of Konsole."
    ${EndIf}
FunctionEnd

!macro CheckClosed relative
    ${If} ${FileExists} "$Root\${relative}"
        System::Call 'kernel32::CreateFileW(w "$Root\${relative}", i 0x40000000, i 7, p 0, i 3, i 0x00200000, p 0) p.r0'
        ${If} $0 P= -1
            !insertmacro Fail "Close Konsole and its bundled shells before uninstalling. Windows has locked ${relative}."
        ${EndIf}
        System::Call 'kernel32::CloseHandle(p r0)'
    ${EndIf}
!macroend

Section "Uninstall"
    !include "Guards.nsh"
    !insertmacro CheckClosed "konsole.exe"
    !insertmacro CheckClosed "OpenConsole.exe"
    !insertmacro CheckClosed "shells\pwsh\pwsh.exe"
    SetOutPath "${PARENT_DIR}"
    ClearErrors
    !include "RemoveFiles.nsh"
    ${If} ${Errors}
        !insertmacro Fail "Windows could not remove some application files. Close any running sessions, then run the uninstaller again."
    ${EndIf}
    StrCpy $Folder "${DESKTOP_DIR}"
    StrCpy $Key "Desktop"
    Call un.FindShortcut
    ${If} $Owned = 1
        Delete "$Shortcut"
    ${EndIf}
    StrCpy $Folder "${START_DIR}"
    StrCpy $Key "StartMenu"
    Call un.FindShortcut
    ${If} $Owned = 1
        Delete "$Shortcut"
    ${EndIf}
    !insertmacro UnregisterApplication
    Delete "$Root\${RECORD}"
    Delete "$Root\Uninstall.exe"
    !include "RemoveDirs.nsh"
    RMDir "$Root"
SectionEnd
