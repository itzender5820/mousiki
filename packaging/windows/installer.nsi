; =====================================================================
;  Mousiki Windows Installer (NSIS script) -- native build
; ---------------------------------------------------------------------
;  Build (on Windows, or in CI -- the CI job does all of this):
;      1. build mousiki.exe            (MSVC + vcpkg x64-windows-static)
;      2. download yt-dlp.exe          (yt-dlp's latest release)
;      3. copy both next to this script, then:
;             choco install nsis
;             cd packaging\windows
;             makensis installer.nsi
;    -> mousiki-installer.exe
;
;  The installer needs no admin rights and downloads nothing: it places
;  mousiki.exe + yt-dlp.exe + Mousiki.bat under %LOCALAPPDATA%\Programs
;  and makes Start Menu / desktop shortcuts. Optionally it installs
;  ffmpeg via winget (needed for online streaming).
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
Section "Mousiki (required)" SecMain
  SectionIn RO
  SetOutPath "$INSTDIR"
  File "Mousiki.bat"
  File "mousiki.exe"
  File "yt-dlp.exe"

  ; Start Menu + Add/Remove Programs entries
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

Section "ffmpeg (needed for online streaming)" SecFfmpeg
  ; Already on PATH? ('where ffmpeg' exits 0 when found)
  nsExec::ExecToLog 'cmd /c where ffmpeg'
  Pop $0
  IntCmp $0 0 SecFfmpeg_done
  MessageBox MB_YESNO|MB_ICONQUESTION "ffmpeg is not installed.$\r$\n$\r$\nOnline streaming needs it. Install it now via winget (Windows' built-in package manager)?$\r$\n$\r$\nYou can also skip this and install it later with:$\r$\n    winget install Gyan.FFmpeg" IDYES SecFfmpeg_install
  Goto SecFfmpeg_done
  SecFfmpeg_install:
    DetailPrint "Installing ffmpeg via winget (this can take a few minutes)..."
    ExecWait 'winget install -e --id Gyan.FFmpeg --accept-source-agreements --accept-package-agreements'
    IfErrors 0 SecFfmpeg_done
    MessageBox MB_OK|MB_ICONEXCLAMATION "The winget install failed, or winget is not available on this Windows version.$\r$\nInstall ffmpeg manually from https://ffmpeg.org/download.html and make sure it is on your PATH."
  SecFfmpeg_done:
SectionEnd

; ----------------------------------------------------------- uninstall
Section "Uninstall"
  Delete "$INSTDIR\Mousiki.bat"
  Delete "$INSTDIR\mousiki.exe"
  Delete "$INSTDIR\yt-dlp.exe"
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
  !insertmacro MUI_DESCRIPTION_TEXT ${SecMain} "The player and its streaming backend (required)."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "Put a Mousiki icon on the desktop."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecFfmpeg} "Recommended: ffmpeg decodes online streams. Installs it via winget when missing."
!insertmacro MUI_FUNCTION_DESCRIPTION_END
