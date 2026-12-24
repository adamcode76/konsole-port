; SPDX-License-Identifier: GPL-2.0-or-later
; Per-user resources. The fixture supplies a substitute file with isolated paths.
!define PARENT_DIR "$LOCALAPPDATA\Programs"
!define DESKTOP_DIR "$DESKTOP"
!define START_DIR "$SMPROGRAMS"
!define WORKING_DIR "$PROFILE"
!define ARP_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Konsole-Windows"

!macro CheckRegistration
    ReadRegStr $0 HKCU "${ARP_KEY}" "InstallLocation"
    ${If} $0 != ""
    ${AndIf} $0 != "$INSTDIR"
        !insertmacro Fail "Another application is registered under this installer’s name. Nothing has been changed."
    ${EndIf}
!macroend

!macro RegisterApplication
    ClearErrors
    WriteRegStr HKCU "${ARP_KEY}" "DisplayName" "Konsole"
    WriteRegStr HKCU "${ARP_KEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${ARP_KEY}" "Publisher" "Local build of KDE Konsole"
    WriteRegStr HKCU "${ARP_KEY}" "Comments" "Modified native Windows 11 x64 build from KDE sources"
    WriteRegStr HKCU "${ARP_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${ARP_KEY}" "DisplayIcon" '"$INSTDIR\konsole.exe",0'
    WriteRegStr HKCU "${ARP_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${ARP_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegStr HKCU "${ARP_KEY}" "URLInfoAbout" "https://konsole.kde.org/"
    WriteRegDWORD HKCU "${ARP_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${ARP_KEY}" "NoRepair" 1
    WriteRegDWORD HKCU "${ARP_KEY}" "EstimatedSize" ${SPACE_KIB}
    ${If} ${Errors}
        !insertmacro Fail "Windows could not register Konsole. To remove the extracted files, run $INSTDIR\Uninstall.exe."
    ${EndIf}
!macroend

!macro UnregisterApplication
    ReadRegStr $0 HKCU "${ARP_KEY}" "InstallLocation"
    ${If} $0 == "$INSTDIR"
        DeleteRegKey HKCU "${ARP_KEY}"
    ${EndIf}
!macroend
