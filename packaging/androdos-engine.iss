; SPDX-License-Identifier: Apache-2.0
; AndroDos Engine installer for Windows x64 (M6 release candidate,
; docs/INSTALLER.md). Built and signed in CI by scripts/installer/installer-build.py
; from the owner bundle of a qualified gate job; never edited by hand per build.
; Saved as UTF-8 with a byte-order mark (Hebrew and French text).
;
; Per user, no administrator: the program in %LOCALAPPDATA%\Programs\AndroDos Engine,
; the apps' data in %LOCALAPPDATA%\AndroDos Engine (with the apps' AppContainer
; profiles). Every install replaces the program folders, so installing an older
; version over a newer one (rollback) leaves exactly the older version's files;
; the data folder is never touched by an install.
; Uninstall asks whether to delete the apps' data (default: keep); silent
; uninstall keeps it unless /DELETEDATA is given (/KEEPDATA keeps it explicitly).
#ifndef AppVersion
  #error AppVersion is required (/DAppVersion=1.2.3.4)
#endif
#ifndef Payload
  #error Payload is required (/DPayload=<signed payload folder>)
#endif
#ifndef OutputDir
  #define OutputDir "..\artifacts\installer"
#endif
#ifndef OutputBase
  #define OutputBase "AndroDos-Engine-Setup-" + AppVersion + "-x64"
#endif
[Setup]
AppId={{6153C2DA-76DB-4B7D-B624-629A6AA2D247}
AppName=AndroDos Engine
AppVersion={#AppVersion}
AppVerName=AndroDos Engine {#AppVersion}
VersionInfoVersion={#AppVersion}
AppPublisher=AndroDos
AppCopyright=© 2026 AndroDos. כל הזכויות שמורות.
AppPublisherURL=https://github.com/4pdara/androdos
DefaultDirName={localappdata}\Programs\AndroDos Engine
DefaultGroupName=AndroDos Engine
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
OutputDir={#OutputDir}
OutputBaseFilename={#OutputBase}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SetupLogging=yes
UninstallDisplayName=AndroDos Engine {#AppVersion}
SetupIconFile=..\src\AndroDos.Desktop\Assets\AndroDos.ico
UninstallDisplayIcon={uninstallexe}
; Setup and the uninstaller are signed with the same key as every binary in
; the payload: ISCC /Sandrodos=<signtool command with $f> (installer-build.py).
SignTool=androdos
SignedUninstaller=yes
ShowLanguageDialog=no
UsePreviousLanguage=no
[Languages]
; The language of Windows; another one than these gets the first.
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "he"; MessagesFile: "compiler:Languages\Hebrew.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
[CustomMessages]
en.DeleteData=Also delete the apps' data?%nChoose No to keep it for a later install.
he.DeleteData=למחוק גם את נתוני האפליקציות?%nבחר "לא" כדי לשמור אותם להתקנה הבאה.
fr.DeleteData=Supprimer aussi les données des applications ?%nChoisissez « Non » pour les conserver en vue d’une prochaine installation.
[InstallDelete]
Type: filesandordirs; Name: "{app}\engine"
Type: filesandordirs; Name: "{app}\runtime"
Type: filesandordirs; Name: "{app}\framework"
Type: filesandordirs; Name: "{app}\docs"
Type: files; Name: "{app}\owner-run-apk.ps1"
Type: files; Name: "{app}\install-manifest.json"
Type: files; Name: "{app}\LICENSE.txt"
Type: files; Name: "{app}\THIRD-PARTY-NOTICES.txt"
[Files]
Source: "{#Payload}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
[Icons]
Name: "{group}\Run an Android app (APK)"; Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -NoExit -File ""{app}\owner-run-apk.ps1"" -DataRoot ""{localappdata}\AndroDos Engine\Apps"""; WorkingDir: "{app}"
Name: "{group}\Uninstall AndroDos Engine"; Filename: "{uninstallexe}"
[UninstallDelete]
; Reports and logs the run script writes next to itself.
Type: filesandordirs; Name: "{app}"
[Code]
const
  MappingsKey = 'Software\Classes\Local Settings\Software\Microsoft\Windows\CurrentVersion\AppContainer\Mappings';
var
  DeleteData: Boolean;

function DeleteAppContainerProfile(Name: String): Integer;
  external 'DeleteAppContainerProfile@userenv.dll stdcall delayload uninstallonly';

function HasParam(Name: String): Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 1 to ParamCount do
    if CompareText(ParamStr(I), Name) = 0 then Result := True;
end;

function DataRoot(): String;
begin
  Result := ExpandConstant('{localappdata}\AndroDos Engine');
end;

// The apps' AppContainer profiles (run-app's AndroDos.App.<id>, and AndroDos.System.<name>
// of system apps, art/framework/SYSTEM-APPS.md): Windows keeps
// them in the user's registry and %LOCALAPPDATA%\Packages; they go with the data.
procedure RemoveAppProfiles();
var
  Names: TArrayOfString;
  I: Integer;
  Moniker: String;
begin
  if RegGetSubkeyNames(HKCU, MappingsKey, Names) then
    for I := 0 to GetArrayLength(Names) - 1 do
      if RegQueryStringValue(HKCU, MappingsKey + '\' + Names[I], 'Moniker', Moniker) then
        if (Pos('androdos.app.', Lowercase(Moniker)) = 1) or (Pos('androdos.system.', Lowercase(Moniker)) = 1) then
          if DeleteAppContainerProfile(Moniker) = 0 then
            Log('AndroDos data: removed AppContainer profile ' + Moniker)
          else
            Log('AndroDos data: could not remove AppContainer profile ' + Moniker);
end;

// What Windows keeps about the apps' notifications: the name they had (left
// only by an engine that was stopped) and the user's switch in Windows' settings.
procedure RemoveNotificationNames(Parent: String);
var
  Names: TArrayOfString;
  I: Integer;
begin
  if RegGetSubkeyNames(HKCU, Parent, Names) then
    for I := 0 to GetArrayLength(Names) - 1 do
      if Pos('androdos.app.', Lowercase(Names[I])) = 1 then
        RegDeleteKeyIncludingSubkeys(HKCU, Parent + '\' + Names[I]);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  ResultCode: Integer;
begin
  if CurUninstallStep = usUninstall then
  begin
    if HasParam('/DELETEDATA') then
      DeleteData := True
    else if HasParam('/KEEPDATA') or UninstallSilent() then
      DeleteData := False
    else
      DeleteData := MsgBox(CustomMessage('DeleteData') + #13#10#13#10 + DataRoot(),
        mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES;
  end;
  if CurUninstallStep = usPostUninstall then
  begin
    if DeleteData then
    begin
      RemoveAppProfiles();
      RemoveNotificationNames('Software\Classes\AppUserModelId');
      RemoveNotificationNames('Software\Microsoft\Windows\CurrentVersion\Notifications\Settings');
      if DirExists(DataRoot()) then DelTree(DataRoot(), True, True, True);
      if DirExists(DataRoot()) then
        Exec(ExpandConstant('{cmd}'), '/C rmdir /S /Q "' + DataRoot() + '"', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
      if DirExists(DataRoot()) then Log('AndroDos data: delete failed') else Log('AndroDos data: deleted');
    end
    else
      Log('AndroDos data: kept');
    // Only if empty: the per-user programs folder Setup may have created.
    RemoveDir(ExpandConstant('{localappdata}\Programs'));
  end;
end;
