; Installer for Multistream Dock (OBS Studio 33+ plugin layout).
; Build: makensis /DVERSION=1.0.0 /DSTAGE=<folder containing obs-multistream-dock\> /DOUTFILE=<exe> installer.nsi

Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"

!ifndef VERSION
  !define VERSION "0.0.0"
!endif
!ifndef STAGE
  !define STAGE "..\stage"
!endif
!ifndef OUTFILE
  !define OUTFILE "obs-multistream-dock-${VERSION}-windows-x64-installer.exe"
!endif

!define PLUGIN "obs-multistream-dock"
!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${PLUGIN}"

Name "Multistream Dock ${VERSION}"
OutFile "${OUTFILE}"
RequestExecutionLevel admin
; Real folder is set in .onInit: with SetShellVarContext all, $APPDATA = C:\ProgramData
InstallDir "$PROGRAMFILES64\obs-studio-plugins-placeholder"
ShowInstDetails show
SetCompressor /SOLID lzma

!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "Multistream Dock ${VERSION}"
!define MUI_WELCOMEPAGE_TEXT "This installs the Multistream dock for OBS Studio 33 or newer.$\r$\n$\r$\nClose OBS Studio before continuing."
!define MUI_FINISHPAGE_TEXT "Start OBS Studio and open Docks > Multistream."
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  SetShellVarContext all
  StrCpy $INSTDIR "$APPDATA\obs-studio\plugins"
  ; Refuse to install over a running OBS (its DLLs would be locked).
  nsExec::ExecToStack 'cmd /c tasklist /FI "IMAGENAME eq obs64.exe" /NH | find /I "obs64.exe"'
  Pop $0 ; exit code (0 = OBS found)
  Pop $1 ; output
  ${If} $0 == 0
    MessageBox MB_OKCANCEL|MB_ICONEXCLAMATION "OBS Studio is running. Close it, then click OK." IDOK +2
    Abort
  ${EndIf}
FunctionEnd

Section "Install"
  SetShellVarContext all
  ; Replace any previous copy of this plugin only.
  RMDir /r "$INSTDIR\${PLUGIN}"
  SetOutPath "$INSTDIR"
  File /r "${STAGE}\${PLUGIN}"

  WriteUninstaller "$INSTDIR\${PLUGIN}\uninstall.exe"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayName" "Multistream Dock for OBS Studio"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINST_KEY}" "Publisher" "obs-multistream-dock"
  WriteRegStr HKLM "${UNINST_KEY}" "UninstallString" '"$INSTDIR\${PLUGIN}\uninstall.exe"'
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoRepair" 1
SectionEnd

Section "Uninstall"
  SetShellVarContext all
  ; $INSTDIR is the plugin folder here (where uninstall.exe lives). Remove only it.
  RMDir /r "$INSTDIR"
  DeleteRegKey HKLM "${UNINST_KEY}"
SectionEnd
