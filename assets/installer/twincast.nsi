!include "MUI2.nsh"

Name "TwinCast Radio Suite Pro 4.3.2"
OutFile "TwinCast-Setup.exe"
InstallDir "$PROGRAMFILES64\TwinCast Radio Suite Pro"
InstallDirRegKey HKLM "Software\TwinCast\RadioSuitePro" "InstallDir"
RequestExecutionLevel admin

!define MUI_ICON "..\icons\twincast.ico"
!define MUI_UNICON "..\icons\twincast.ico"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "Spanish"
!insertmacro MUI_LANGUAGE "English"

Section "TwinCast Core & Desktop" SecMain
    SetOutPath "$INSTDIR"
    File /r "dist_win\*.*"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    WriteRegStr HKLM "Software\TwinCast\RadioSuitePro" "InstallDir" "$INSTDIR"
    CreateDirectory "$SMPROGRAMS\TwinCast Radio Suite Pro"
    CreateShortcut "$SMPROGRAMS\TwinCast Radio Suite Pro\TwinCast Radio Suite Pro.lnk" "$INSTDIR\twincast-desktop.exe" "" "$INSTDIR\twincast-desktop.exe" 0
    CreateShortcut "$SMPROGRAMS\TwinCast Radio Suite Pro\Desinstalar.lnk" "$INSTDIR\Uninstall.exe"
    CreateShortcut "$DESKTOP\TwinCast Radio Suite Pro.lnk" "$INSTDIR\twincast-desktop.exe" "" "$INSTDIR\twincast-desktop.exe" 0
SectionEnd

Section "Uninstall"
    ; Preserve user data directory during upgrades/uninstalls unless manually removed
    Delete "$DESKTOP\TwinCast Radio Suite Pro.lnk"
    RMDir /r "$SMPROGRAMS\TwinCast Radio Suite Pro"
    Delete "$INSTDIR\twincast-desktop.exe"
    Delete "$INSTDIR\twincast-engine.exe"
    Delete "$INSTDIR\*.dll"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir /r "$INSTDIR\ui"
    RMDir /r "$INSTDIR\plugins"
    RMDir /r "$INSTDIR\config"
    RMDir /r "$INSTDIR\platforms"
    RMDir /r "$INSTDIR\styles"
    RMDir /r "$INSTDIR\tls"
    RMDir /r "$INSTDIR\networkinformation"
    RMDir /r "$INSTDIR\imageformats"
    RMDir /r "$INSTDIR\iconengines"
    RMDir /r "$INSTDIR\qml"
    RMDir "$INSTDIR"
SectionEnd
