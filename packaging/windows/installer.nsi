; =====================================================================
;  Mousiki Windows Installer (NSIS script)
; ---------------------------------------------------------------------
;  Build (on Windows, or in CI):
;      choco install nsis        (once)
;      makensis packaging\windows\installer.nsi
;    -> produces mousiki-installer.exe next to this script's directory
;       (run from packaging/windows/ so File "Mousiki.bat" resolves)
;
;  The installer itself needs no admin rights and downloads nothing:
;  it places Mousiki.bat + a Start Menu shortcut. The one-time WSL +
;  mousiki setup happens on first launch (or immediately below, if the
;  "Set up now" component is left checked -- the default).
; =====================================================================

Unicode true
Name "Mousiki"
OutFile "mousiki-installer.exe"
InstallDir "$LOCALAPPDATA\Programs\Mousiki"
InstallDirRegKey HKCU "Software\Mousiki" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma

!include "MUI2.nsh"

; ---------------------------------------------------------------- pages
!define MUI_WELCOMEFINISHPAGE_BITMAP "${NSISDIR}\Contrib\Graphics\Wizard\win.bmp"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\Mousiki.bat"
!define MUI_FINISHPAGE_RUN_TEXT "Open Mousiki now"
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

; ------------------------------------------------------------- sections
Section "Mousiki launcher" SecMain
  SectionIn RO
  SetOutPath "$INSTDIR"
  File "Mousiki.bat"

  ; Start Menu + registry entries
  CreateDirectory "$SMPROGRAMS\Mousiki"
  CreateShortcut "$SMPROGRAMS\Mousiki\Mousiki.lnk" "$INSTDIR\Mousiki.bat" "" "$INSTDIR\Mousiki.bat" 0
  WriteRegStr HKCU "Software\Mousiki" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Mousiki" "DisplayName" "Mousiki"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Mousiki" "DisplayVersion" "0.1.0"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Mousiki" "Publisher" "Basheer-io"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Mousiki" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Mousiki" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Mousiki" "NoModify" 1
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Mousiki" "NoRepair" 1

  WriteUninstaller "$INSTDIR\uninstall.exe"
SectionEnd

Section "Desktop shortcut" SecDesktop
  CreateShortcut "$DESKTOP\Mousiki.lnk" "$INSTDIR\Mousiki.bat" "" "$INSTDIR\Mousiki.bat" 0
SectionEnd

Section "Set up now (one-time WSL install of mousiki)" SecSetup
  ; Runs the same launcher in setup-only mode. A console window opens and
  ; may ask for the WSL password -- the launcher explains everything on
  ; screen. If WSL is not installed yet, it opens the install guide and
  ; the user can finish later by launching Mousiki normally.
  ExecWait '"$INSTDIR\Mousiki.bat" /setup'
SectionEnd

; ----------------------------------------------------------- uninstall
Section "Uninstall"
  Delete "$INSTDIR\Mousiki.bat"
  Delete "$INSTDIR\uninstall.exe"
  RMDir  "$INSTDIR"
  Delete "$DESKTOP\Mousiki.lnk"
  Delete "$SMPROGRAMS\Mousiki\Mousiki.lnk"
  RMDir  "$SMPROGRAMS\Mousiki"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Mousiki"
  DeleteRegKey HKCU "Software\Mousiki"
SectionEnd

; ------------------------------------------------------- descriptions
!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecMain} "The Mousiki launcher (required). Double-click it any time to open the player."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "Put a Mousiki icon on the desktop."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecSetup} "Recommended: downloads and installs mousiki inside WSL right now (~40 MB, one time). You can also skip this and let the first launch do it."
!insertmacro MUI_FUNCTION_DESCRIPTION_END
