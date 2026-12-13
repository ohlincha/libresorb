; Installer for LibreSorb on Windows XP (and later 32/64-bit Windows): NSIS, built on Linux by build-xp.sh:
;   makensis -DAppVersion=x.y.z -DDistDir=<folder with the two .exe> -DOutFile=<setup.exe> libresorb-xp.nsi
; Installs alongside the analyser's own software; nothing of it is changed.
Unicode true
!include "MUI2.nsh"

!ifndef AppVersion
  !define AppVersion "0.0.0"
!endif
!define Root "..\.."
!define UninstKey "Software\Microsoft\Windows\CurrentVersion\Uninstall\LibreSorb"

Name "LibreSorb ${AppVersion}"
OutFile "${OutFile}"
InstallDir "$PROGRAMFILES\LibreSorb"
InstallDirRegKey HKLM "Software\LibreSorb" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
BrandingText "LibreSorb ${AppVersion}"

VIProductVersion "${AppVersion}.0"
VIAddVersionKey "ProductName" "LibreSorb"
VIAddVersionKey "FileDescription" "LibreSorb installer"
VIAddVersionKey "FileVersion" "${AppVersion}"
VIAddVersionKey "LegalCopyright" "C. André Ohlin, Umeå University. MIT licence"

!define MUI_ICON "${Root}\resources\icon.ico"
!define MUI_UNICON "${Root}\resources\icon.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\LibreSorb.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Start LibreSorb"

!insertmacro MUI_PAGE_LICENSE "${Root}\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "LibreSorb" SecMain
  SectionIn RO
  SetShellVarContext all
  SetOutPath "$INSTDIR"
  File "${DistDir}\LibreSorb.exe"
  File "${DistDir}\LibreSorbCLI.exe"
  File /oname=LICENSE.txt "${Root}\LICENSE"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateDirectory "$SMPROGRAMS\LibreSorb"
  CreateShortcut "$SMPROGRAMS\LibreSorb\LibreSorb.lnk" "$INSTDIR\LibreSorb.exe"
  CreateShortcut "$SMPROGRAMS\LibreSorb\LibreSorb (simulator, no instrument).lnk" "$INSTDIR\LibreSorb.exe" "--demo"
  CreateShortcut "$SMPROGRAMS\LibreSorb\Uninstall LibreSorb.lnk" "$INSTDIR\Uninstall.exe"
  WriteRegStr HKLM "Software\LibreSorb" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "${UninstKey}" "DisplayName" "LibreSorb"
  WriteRegStr HKLM "${UninstKey}" "DisplayVersion" "${AppVersion}"
  WriteRegStr HKLM "${UninstKey}" "Publisher" "C. André Ohlin, Umeå University"
  WriteRegStr HKLM "${UninstKey}" "URLInfoAbout" "https://github.com/ohlincha/libresorb"
  WriteRegStr HKLM "${UninstKey}" "DisplayIcon" "$INSTDIR\LibreSorb.exe"
  WriteRegStr HKLM "${UninstKey}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UninstKey}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegDWORD HKLM "${UninstKey}" "NoModify" 1
  WriteRegDWORD HKLM "${UninstKey}" "NoRepair" 1
SectionEnd

Section "Desktop shortcut" SecDesktop
  SetShellVarContext all
  CreateShortcut "$DESKTOP\LibreSorb.lnk" "$INSTDIR\LibreSorb.exe"
SectionEnd

Section "Uninstall"
  SetShellVarContext all
  Delete "$INSTDIR\LibreSorb.exe"
  Delete "$INSTDIR\LibreSorbCLI.exe"
  Delete "$INSTDIR\LICENSE.txt"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\LibreSorb\*.lnk"
  RMDir "$SMPROGRAMS\LibreSorb"
  Delete "$DESKTOP\LibreSorb.lnk"
  DeleteRegKey HKLM "${UninstKey}"
  DeleteRegValue HKLM "Software\LibreSorb" "InstallDir"
  DeleteRegKey /ifempty HKLM "Software\LibreSorb"
SectionEnd
