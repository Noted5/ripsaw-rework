; Installer for "Ripsaw for OBS" on Windows x64 (decision 025). Built by scripts/make-installer.ps1 with
;   makensis -DVERSION=... -DPAYLOAD=folder -DOUT=file ripsaw.nsi
; Installs for the current user, without administrator rights. Only the USB driver step asks for them, and
; that is a separate program (ripsaw-driver.exe).
Unicode true
!include MUI2.nsh
!include LogicLib.nsh
!include x64.nsh

!define APP "Ripsaw for OBS"
!define UNINST "Software\Microsoft\Windows\CurrentVersion\Uninstall\RipsawForOBS"
!define RUN "Software\Microsoft\Windows\CurrentVersion\Run"
!define RUNNAME "RipsawLedHelper"

Name "${APP}"
OutFile "${OUT}"
InstallDir "$LOCALAPPDATA\Programs\${APP}"
RequestExecutionLevel user
SetCompressor /SOLID lzma
BrandingText "Not made or supported by Razer or AVerMedia"
Var Plugin

!define MUI_COMPONENTSPAGE_SMALLDESC
!define MUI_WELCOMEPAGE_TEXT "This installs the Razer Ripsaw source for OBS Studio 33 or later.$\r$\n$\r$\nClose OBS and plug the Ripsaw into a USB 3 port before you continue."
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TEXT "Open OBS, click + under Sources and choose Razer Ripsaw."
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\Read me.txt"
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Open the read me"
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; Finds the plugin folder, makes sure OBS has let go of the plugin, then stops the LED helper.
!macro PREPARE UN
Function ${UN}Prepare
    ReadEnvStr $Plugin ProgramData
    ${If} $Plugin == ""
        MessageBox MB_OK|MB_ICONSTOP "Windows' ProgramData folder can't be found." /SD IDOK
        Abort
    ${EndIf}
    StrCpy $Plugin "$Plugin\obs-studio\plugins\obs-ripsaw"
    ${DoWhile} ${FileExists} "$Plugin\obs-ripsaw.dll"
        ClearErrors
        Delete "$Plugin\obs-ripsaw.dll"
        ${If} ${Errors}
            MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "OBS is still open. Close it, then choose Retry." /SD IDCANCEL IDRETRY +2
            Abort
        ${EndIf}
    ${Loop}
    ${If} ${FileExists} "$INSTDIR\ripsaw-led-agent.exe"
        ExecWait '"$INSTDIR\ripsaw-led-agent.exe" --stop'
        Sleep 500
    ${EndIf}
FunctionEnd
!macroend
!insertmacro PREPARE ""
!insertmacro PREPARE "un."

Function .onInit
    ${IfNot} ${RunningX64}
        MessageBox MB_OK|MB_ICONSTOP "This needs a 64-bit version of Windows." /SD IDOK
        Abort
    ${EndIf}
FunctionEnd

Section "OBS plugin" SecPlugin
    SectionIn RO
    Call Prepare
    RMDir /r "$Plugin"
    ClearErrors
    SetOutPath "$Plugin"
    File "${PAYLOAD}\obs-ripsaw\obs-ripsaw.dll"
    SetOutPath "$Plugin\data\locale"
    File "${PAYLOAD}\obs-ripsaw\data\locale\*.ini"
    SetOutPath "$INSTDIR"
    File "${PAYLOAD}\ripsaw-led-agent.exe"
    File "${PAYLOAD}\ripsaw-driver.exe"
    File "${PAYLOAD}\ripsawctl.exe"
    File "${PAYLOAD}\Read me.txt"
    File "${PAYLOAD}\NOTICE.txt"
    ${If} ${Errors}
        MessageBox MB_OK|MB_ICONSTOP "Some files couldn't be written, so the installation isn't complete." /SD IDOK
        Abort
    ${EndIf}
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    CreateDirectory "$SMPROGRAMS\${APP}"
    CreateShortcut "$SMPROGRAMS\${APP}\Ripsaw USB driver.lnk" "$INSTDIR\ripsaw-driver.exe"
    CreateShortcut "$SMPROGRAMS\${APP}\Read me.lnk" "$INSTDIR\Read me.txt"
    WriteRegStr HKCU "${UNINST}" "DisplayName" "${APP}"
    WriteRegStr HKCU "${UNINST}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${UNINST}" "Publisher" "Ripsaw rework"
    WriteRegStr HKCU "${UNINST}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINST}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${UNINST}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKCU "${UNINST}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINST}" "NoRepair" 1
    ; the next section turns it on again if it is chosen
    DeleteRegValue HKCU "${RUN}" "${RUNNAME}"
SectionEnd

Section "LED helper" SecLed
    WriteRegStr HKCU "${RUN}" "${RUNNAME}" '"$INSTDIR\ripsaw-led-agent.exe"'
    Exec '"$INSTDIR\ripsaw-led-agent.exe"'
SectionEnd

Section "USB driver" SecDriver
    IfSilent +2 ; it asks questions
    ExecWait '"$INSTDIR\ripsaw-driver.exe" --installer'
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
!insertmacro MUI_DESCRIPTION_TEXT ${SecPlugin} "The Razer Ripsaw source for OBS."
!insertmacro MUI_DESCRIPTION_TEXT ${SecLed} "Starts with Windows and turns the card's LED off when OBS isn't using the card."
!insertmacro MUI_DESCRIPTION_TEXT ${SecDriver} "Checks the card's USB driver and sets it up if needed. Windows then asks for your permission."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "Uninstall"
    Call un.Prepare
    RMDir /r "$Plugin"
    DeleteRegValue HKCU "${RUN}" "${RUNNAME}"
    DeleteRegKey HKCU "${UNINST}"
    Delete "$SMPROGRAMS\${APP}\Ripsaw USB driver.lnk"
    Delete "$SMPROGRAMS\${APP}\Read me.lnk"
    RMDir "$SMPROGRAMS\${APP}"
    Delete "$INSTDIR\ripsaw-led-agent.exe"
    Delete "$INSTDIR\ripsaw-driver.exe"
    Delete "$INSTDIR\ripsawctl.exe"
    Delete "$INSTDIR\Read me.txt"
    Delete "$INSTDIR\NOTICE.txt"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
    MessageBox MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2 "Delete the Ripsaw logs too?" /SD IDNO IDNO +2
    RMDir /r "$LOCALAPPDATA\obs-ripsaw"
SectionEnd
