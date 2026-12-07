; ============================================================================
; Concept UrbanChain 概念都市链 v5.23.1 - Windows installer (NSIS)
;
; Build prerequisites:
;   - out\staging\Concept UrbanChain.exe  (Tauri release host)
;   - build\uc_sidecar.exe                (C++ core)
;   - data\鹤汀兰都.cuc5                   (bundled example)
;   - docs\独立桌面.md                     (installed as README.md)
;
; Run tools\build_installer.bat from the repository root.
; The installer is per-user (no administrator prompt) and keeps the user's
; city library under %LOCALAPPDATA%\ConceptUrbanChain untouched on uninstall.
; ============================================================================

Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"

!define PRODUCT_NAME "Concept UrbanChain 概念都市链 v5.23.1"
!define PRODUCT_VERSION "5.23.1"
!define PRODUCT_PUBLISHER "Concept UrbanChain"
!define PRODUCT_EXE "Concept UrbanChain.exe"
!define PRODUCT_REG_KEY "Software\Concept UrbanChain"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\ConceptUrbanChain"
!define HOST_EXE "F:\dev-tools\build\uc-installer\host.exe"

Name "${PRODUCT_NAME}"
OutFile "F:/dev-tools/build/uc-installer/Concept UrbanChain 概念都市链 v5.23.1-setup.exe"
InstallDir "$LOCALAPPDATA\Programs\Concept UrbanChain"
InstallDirRegKey HKCU "${PRODUCT_REG_KEY}" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma
SetCompressorDictSize 64
XPStyle on
BrandingText "${PRODUCT_NAME}"

VIProductVersion "5.23.1.0"
VIAddVersionKey /LANG=2052 "ProductName" "${PRODUCT_NAME}"
VIAddVersionKey /LANG=2052 "CompanyName" "${PRODUCT_PUBLISHER}"
VIAddVersionKey /LANG=2052 "FileDescription" "${PRODUCT_NAME} 安装程序"
VIAddVersionKey /LANG=2052 "FileVersion" "${PRODUCT_VERSION}"
VIAddVersionKey /LANG=2052 "ProductVersion" "${PRODUCT_VERSION}"
VIAddVersionKey /LANG=2052 "LegalCopyright" "Concept UrbanChain"

!define MUI_ICON "F:\dev-tools\build\uc-installer\installer.ico"
!define MUI_UNICON "F:\dev-tools\build\uc-installer\installer.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\${PRODUCT_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "启动 ${PRODUCT_NAME}"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "SimpChinese"
!insertmacro MUI_LANGUAGE "English"


Section "Install"
  SetShellVarContext current
  nsExec::ExecToLog 'taskkill /F /IM "Concept UrbanChain.exe"'
  Pop $0
  nsExec::ExecToLog 'taskkill /F /IM "uc_sidecar.exe"'
  Pop $0
  Sleep 300
  SetOutPath "$INSTDIR"
  File "${HOST_EXE}"
  Delete /REBOOTOK "$INSTDIR\${PRODUCT_EXE}"
  Rename "$INSTDIR\host.exe" "$INSTDIR\${PRODUCT_EXE}"
  File "F:\dev-tools\build\uc-installer\uc_sidecar.exe"
  File /oname=README.md "F:\dev-tools\build\uc-installer\README.md"

  SetOutPath "$INSTDIR\data"
  File /oname=鹤汀兰都.cuc5 "F:\dev-tools\build\uc-installer\example.cuc5"

  ; Seed the example city into the per-user library on first install.
  ; Do not overwrite a city the user already has.
  IfFileExists "$LOCALAPPDATA\com.concept.urbanchain\data\cities\hetin-landu\manifest.json" uc_seed_example_done
  SetOutPath "$LOCALAPPDATA\com.concept.urbanchain\data\cities\hetin-landu"
  File "F:\dev-tools\build\uc-installer\example-city\manifest.json"
  File "F:\dev-tools\build\uc-installer\example-city\map.cuc5m"
  File "F:\dev-tools\build\uc-installer\example-city\stations.cuc5s"
  File "F:\dev-tools\build\uc-installer\example-city\network.cuc5n"
  uc_seed_example_done:
  SetOutPath "$INSTDIR"

  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\Uninstall.exe"

  CreateDirectory "$SMPROGRAMS\Concept UrbanChain 概念都市链 v5.23.1"
  CreateShortcut "$SMPROGRAMS\Concept UrbanChain 概念都市链 v5.23.1\Concept UrbanChain.lnk" "$INSTDIR\${PRODUCT_EXE}"
  CreateShortcut "$DESKTOP\Concept UrbanChain.lnk" "$INSTDIR\${PRODUCT_EXE}"

  WriteRegStr HKCU "${PRODUCT_REG_KEY}" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "${PRODUCT_NAME}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${PRODUCT_VERSION}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "Publisher" "${PRODUCT_PUBLISHER}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\${PRODUCT_EXE}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
SectionEnd

Section "Uninstall"
  SetShellVarContext current
  nsExec::ExecToLog 'taskkill /F /IM "Concept UrbanChain.exe"'
  Pop $0
  nsExec::ExecToLog 'taskkill /F /IM "uc_sidecar.exe"'
  Pop $0
  Sleep 500
  ; Remove the install directory, including leftovers. /REBOOTOK schedules
  ; deletion after a reboot if a file is still locked.
  RMDir /r /REBOOTOK "$INSTDIR"

  Delete "$SMPROGRAMS\Concept UrbanChain 概念都市链 v5.23.1\Concept UrbanChain.lnk"
  RMDir "$SMPROGRAMS\Concept UrbanChain 概念都市链 v5.23.1"
  Delete "$DESKTOP\Concept UrbanChain.lnk"

  DeleteRegKey HKCU "${UNINSTALL_KEY}"
  DeleteRegKey HKCU "${PRODUCT_REG_KEY}"
SectionEnd

