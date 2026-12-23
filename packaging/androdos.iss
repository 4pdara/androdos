#define AppVersion "0.2.0-beta.11"
; One Setup for the manager and the engine: when EngineSetup is defined (the
; pinned, CI-signed engine installer, see windows.yml), it is unpacked to {tmp}
; and run silently after the manager is installed; uninstalling AndroDos runs
; the engine's uninstaller silently, which keeps the apps' data.
[Setup]
AppId={{9C916701-CC7B-42B4-A0DD-045035A52153}
AppName=AndroDos
AppVersion={#AppVersion}
VersionInfoVersion=0.2.0.11
AppPublisher=AndroDos
AppPublisherURL=https://github.com/4pdara/androdos
AppCopyright=© 2026 AndroDos. כל הזכויות שמורות.
DefaultDirName={localappdata}\Programs\AndroDos
DefaultGroupName=AndroDos
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\artifacts
OutputBaseFilename=AndroDos-Setup-0.2.0-beta.11-x64
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\AndroDos.exe
SetupIconFile=..\src\AndroDos.Desktop\Assets\AndroDos.ico
ChangesAssociations=yes
[Files]
Source: "..\artifacts\desktop\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
#ifdef EngineSetup
Source: "{#EngineSetup}"; DestDir: "{tmp}"; DestName: "AndroDos-Engine-Setup.exe"; Flags: deleteafterinstall
#endif
[Registry]
; App files (AndroDos.Core OpenRequests): a double click opens them in AndroDos where the user has not chosen another
; program (Windows keeps that choice, and Setup does not touch it), "Open with" offers AndroDos, and the file's own
; menu has "open in AndroDos" whatever opens it by default. All of it is this user's, and uninstalling removes it.
Root: HKCU; Subkey: "Software\Classes\AndroDos.App"; ValueType: string; ValueData: "אפליקציית Android"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\AndroDos.App\DefaultIcon"; ValueType: string; ValueData: "{app}\AndroDos.exe,0"
Root: HKCU; Subkey: "Software\Classes\AndroDos.App\shell\open"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "AndroDos"
Root: HKCU; Subkey: "Software\Classes\AndroDos.App\shell\open\command"; ValueType: string; ValueData: """{app}\AndroDos.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\.apk"; ValueType: string; ValueData: "AndroDos.App"; Flags: uninsdeletekeyifempty; Check: OpensNothing('.apk')
Root: HKCU; Subkey: "Software\Classes\.apk\OpenWithProgids"; ValueType: string; ValueName: "AndroDos.App"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apk\shell\AndroDos"; ValueType: string; ValueName: "MUIVerb"; ValueData: "פתח ב-AndroDos"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apk\shell\AndroDos"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\AndroDos.exe,0"
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apk\shell\AndroDos\command"; ValueType: string; ValueData: """{app}\AndroDos.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\.apks"; ValueType: string; ValueData: "AndroDos.App"; Flags: uninsdeletekeyifempty; Check: OpensNothing('.apks')
Root: HKCU; Subkey: "Software\Classes\.apks\OpenWithProgids"; ValueType: string; ValueName: "AndroDos.App"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apks\shell\AndroDos"; ValueType: string; ValueName: "MUIVerb"; ValueData: "פתח ב-AndroDos"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apks\shell\AndroDos"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\AndroDos.exe,0"
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apks\shell\AndroDos\command"; ValueType: string; ValueData: """{app}\AndroDos.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\.apkm"; ValueType: string; ValueData: "AndroDos.App"; Flags: uninsdeletekeyifempty; Check: OpensNothing('.apkm')
Root: HKCU; Subkey: "Software\Classes\.apkm\OpenWithProgids"; ValueType: string; ValueName: "AndroDos.App"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apkm\shell\AndroDos"; ValueType: string; ValueName: "MUIVerb"; ValueData: "פתח ב-AndroDos"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apkm\shell\AndroDos"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\AndroDos.exe,0"
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apkm\shell\AndroDos\command"; ValueType: string; ValueData: """{app}\AndroDos.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\.xapk"; ValueType: string; ValueData: "AndroDos.App"; Flags: uninsdeletekeyifempty; Check: OpensNothing('.xapk')
Root: HKCU; Subkey: "Software\Classes\.xapk\OpenWithProgids"; ValueType: string; ValueName: "AndroDos.App"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.xapk\shell\AndroDos"; ValueType: string; ValueName: "MUIVerb"; ValueData: "פתח ב-AndroDos"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.xapk\shell\AndroDos"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\AndroDos.exe,0"
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.xapk\shell\AndroDos\command"; ValueType: string; ValueData: """{app}\AndroDos.exe"" ""%1"""
[Icons]
Name: "{group}\AndroDos"; Filename: "{app}\AndroDos.exe"
[Run]
Filename: "{app}\AndroDos.exe"; Description: "Open AndroDos"; Flags: nowait postinstall skipifsilent
#ifdef EngineSetup
[UninstallRun]
Filename: "{localappdata}\Programs\AndroDos Engine\unins000.exe"; Parameters: "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART"; Flags: skipifdoesntexist waituntilterminated; RunOnceId: "AndroDosEngine"
[Code]
var
  EngineFailed: Boolean;

procedure CurStepChanged(CurStep: TSetupStep);
var
  ResultCode: Integer;
begin
  if CurStep = ssPostInstall then
  begin
    WizardForm.StatusLabel.Caption := 'מתקין את מנוע AndroDos...';
    if not Exec(ExpandConstant('{tmp}\AndroDos-Engine-Setup.exe'),
      '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG="' + ExpandConstant('{tmp}\androdos-engine-setup.log') + '"',
      '', SW_HIDE, ewWaitUntilTerminated, ResultCode) or (ResultCode <> 0) then
    begin
      EngineFailed := True;
      Log('Engine setup failed: ' + IntToStr(ResultCode));
      SuppressibleMsgBox('התקנת המנוע של AndroDos נכשלה (קוד ' + IntToStr(ResultCode) + '). אפשר להריץ את ההתקנה שוב.', mbError, MB_OK, IDOK);
    end;
  end;
end;

function GetCustomSetupExitCode: Integer;
begin
  if EngineFailed then Result := 1 else Result := 0;
end;
#endif

[Code]
// An update started by the manager (/SILENT /RELAUNCH=1, AndroDos.Core UpdateClient.StartSetup):
// AndroDos opens again when Setup is done.
<event('CurStepChanged')>
procedure RelaunchAfterUpdate(CurStep: TSetupStep);
var
  ResultCode: Integer;
begin
  if (CurStep = ssDone) and WizardSilent and (ExpandConstant('{param:relaunch|0}') = '1') then
    Exec(ExpandConstant('{app}\AndroDos.exe'), '', ExpandConstant('{app}'), SW_SHOWNORMAL, ewNoWait, ResultCode);
end;

// Whether nothing opens this kind of file by default yet, for this user or for the computer (or AndroDos does, in an
// update, or what did was uninstalled and left its name behind).
function OpensNothing(Ext: String): Boolean;
var
  Kind: String;
begin
  Result := not RegQueryStringValue(HKCR, Ext, '', Kind) or (Kind = '') or (Kind = 'AndroDos.App') or not RegKeyExists(HKCR, Kind + '\shell');
end;

// The default is removed only while it is still AndroDos.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Kinds: TArrayOfString;
  Kind: String;
  I: Integer;
begin
  if CurUninstallStep <> usUninstall then Exit;
  Kinds := ['.apk', '.apks', '.apkm', '.xapk'];
  for I := 0 to GetArrayLength(Kinds) - 1 do
    if RegQueryStringValue(HKCU, 'Software\Classes\' + Kinds[I], '', Kind) and (Kind = 'AndroDos.App') then
      RegDeleteValue(HKCU, 'Software\Classes\' + Kinds[I], '');
end;
