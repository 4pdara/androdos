#define AppVersion "0.2.0-beta.16"
; One Setup for the manager and the engine: when EngineSetup is defined (the
; pinned, CI-signed engine installer, see windows.yml), it is unpacked to {tmp}
; and run silently after the manager is installed; uninstalling AndroDos runs
; the engine's uninstaller silently, which keeps the apps' data.
[Setup]
AppId={{9C916701-CC7B-42B4-A0DD-045035A52153}
AppName=AndroDos
AppVersion={#AppVersion}
VersionInfoVersion=0.2.0.16
AppPublisher=AndroDos
AppPublisherURL=https://github.com/4pdara/androdos
AppCopyright=© 2026 AndroDos. כל הזכויות שמורות.
DefaultDirName={localappdata}\Programs\AndroDos
DefaultGroupName=AndroDos
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\artifacts
OutputBaseFilename=AndroDos-Setup-0.2.0-beta.16-x64
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\AndroDos.exe
SetupIconFile=..\src\AndroDos.Desktop\Assets\AndroDos.ico
ChangesAssociations=yes
ShowLanguageDialog=no
UsePreviousLanguage=no
[Languages]
; The language of Windows; another one than these gets the first.
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "he"; MessagesFile: "compiler:Languages\Hebrew.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
[CustomMessages]
en.InstallingEngine=Installing the AndroDos engine...
he.InstallingEngine=מתקין את מנוע AndroDos...
fr.InstallingEngine=Installation du moteur AndroDos...
en.EngineFailed=The AndroDos engine was not installed (code %1). You can run Setup again.
he.EngineFailed=התקנת המנוע של AndroDos נכשלה (קוד %1). אפשר להריץ את ההתקנה שוב.
fr.EngineFailed=L’installation du moteur AndroDos a échoué (code %1). Vous pouvez relancer l’installation.
en.OpenAndroDos=Open AndroDos
he.OpenAndroDos=פתח את AndroDos
fr.OpenAndroDos=Ouvrir AndroDos
; What stays in Windows after Setup: in the language of AndroDos (InAndroDosLanguage), the same words as in
; src/AndroDos.Core/Languages (OpenInAndroDos, AppFileKind), which AndroDos keeps up to date when its language changes.
FileMenu_en=Open in AndroDos
FileMenu_he=פתח ב-AndroDos
FileMenu_fr=Ouvrir dans AndroDos
FileKind_en=Android app
FileKind_he=אפליקציית Android
FileKind_fr=Application Android
[Files]
Source: "..\artifacts\desktop\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
#ifdef EngineSetup
Source: "{#EngineSetup}"; DestDir: "{tmp}"; DestName: "AndroDos-Engine-Setup.exe"; Flags: deleteafterinstall
#endif
[Registry]
; App files (AndroDos.Core OpenRequests): a double click opens them in AndroDos where the user has not chosen another
; program (Windows keeps that choice, and Setup does not touch it), "Open with" offers AndroDos, and the file's own
; menu has "open in AndroDos" whatever opens it by default. All of it is this user's, and uninstalling removes it.
Root: HKCU; Subkey: "Software\Classes\AndroDos.App"; ValueType: string; ValueData: "{code:InAndroDosLanguage|FileKind}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\AndroDos.App\DefaultIcon"; ValueType: string; ValueData: "{app}\AndroDos.exe,0"
Root: HKCU; Subkey: "Software\Classes\AndroDos.App\shell\open"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "AndroDos"
Root: HKCU; Subkey: "Software\Classes\AndroDos.App\shell\open\command"; ValueType: string; ValueData: """{app}\AndroDos.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\.apk"; ValueType: string; ValueData: "AndroDos.App"; Flags: uninsdeletekeyifempty; Check: OpensNothing('.apk')
Root: HKCU; Subkey: "Software\Classes\.apk\OpenWithProgids"; ValueType: string; ValueName: "AndroDos.App"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apk\shell\AndroDos"; ValueType: string; ValueName: "MUIVerb"; ValueData: "{code:InAndroDosLanguage|FileMenu}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apk\shell\AndroDos"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\AndroDos.exe,0"
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apk\shell\AndroDos\command"; ValueType: string; ValueData: """{app}\AndroDos.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\.apks"; ValueType: string; ValueData: "AndroDos.App"; Flags: uninsdeletekeyifempty; Check: OpensNothing('.apks')
Root: HKCU; Subkey: "Software\Classes\.apks\OpenWithProgids"; ValueType: string; ValueName: "AndroDos.App"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apks\shell\AndroDos"; ValueType: string; ValueName: "MUIVerb"; ValueData: "{code:InAndroDosLanguage|FileMenu}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apks\shell\AndroDos"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\AndroDos.exe,0"
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apks\shell\AndroDos\command"; ValueType: string; ValueData: """{app}\AndroDos.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\.apkm"; ValueType: string; ValueData: "AndroDos.App"; Flags: uninsdeletekeyifempty; Check: OpensNothing('.apkm')
Root: HKCU; Subkey: "Software\Classes\.apkm\OpenWithProgids"; ValueType: string; ValueName: "AndroDos.App"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apkm\shell\AndroDos"; ValueType: string; ValueName: "MUIVerb"; ValueData: "{code:InAndroDosLanguage|FileMenu}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apkm\shell\AndroDos"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\AndroDos.exe,0"
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.apkm\shell\AndroDos\command"; ValueType: string; ValueData: """{app}\AndroDos.exe"" ""%1"""
Root: HKCU; Subkey: "Software\Classes\.xapk"; ValueType: string; ValueData: "AndroDos.App"; Flags: uninsdeletekeyifempty; Check: OpensNothing('.xapk')
Root: HKCU; Subkey: "Software\Classes\.xapk\OpenWithProgids"; ValueType: string; ValueName: "AndroDos.App"; ValueData: ""; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.xapk\shell\AndroDos"; ValueType: string; ValueName: "MUIVerb"; ValueData: "{code:InAndroDosLanguage|FileMenu}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.xapk\shell\AndroDos"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\AndroDos.exe,0"
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\.xapk\shell\AndroDos\command"; ValueType: string; ValueData: """{app}\AndroDos.exe"" ""%1"""
[Icons]
Name: "{group}\AndroDos"; Filename: "{app}\AndroDos.exe"
[Run]
Filename: "{app}\AndroDos.exe"; Description: "{cm:OpenAndroDos}"; Flags: nowait postinstall skipifsilent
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
    WizardForm.StatusLabel.Caption := CustomMessage('InstallingEngine');
    if not Exec(ExpandConstant('{tmp}\AndroDos-Engine-Setup.exe'),
      '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG="' + ExpandConstant('{tmp}\androdos-engine-setup.log') + '"',
      '', SW_HIDE, ewWaitUntilTerminated, ResultCode) or (ResultCode <> 0) then
    begin
      EngineFailed := True;
      Log('Engine setup failed: ' + IntToStr(ResultCode));
      SuppressibleMsgBox(FmtMessage(CustomMessage('EngineFailed'), [IntToStr(ResultCode)]), mbError, MB_OK, IDOK);
    end;
  end;
end;

function GetCustomSetupExitCode: Integer;
begin
  if EngineFailed then Result := 1 else Result := 0;
end;
#endif

[Code]
// The icon of Setup's window belongs to its class too. Windows asks the window itself for its icon, and when that does not
// answer in time, as while Setup closes AndroDos or waits for the disk, the taskbar shows the class's, or without one the
// icon Windows has for any program (a user saw it during an update, 24 December 2026).
function SetClassLong(Wnd: HWND; Index: Integer; Value: Longint): Longint; external 'SetClassLongW@user32.dll stdcall';

procedure KeepIcon(Wnd: HWND);
begin
  SetClassLong(Wnd, -14, SendMessage(Wnd, $7F, 1, 0));  // GCL_HICON, from WM_GETICON ICON_BIG
  SetClassLong(Wnd, -34, SendMessage(Wnd, $7F, 2, 0));  // GCL_HICONSM, from ICON_SMALL2
end;

procedure InitializeWizard;
begin
  KeepIcon(WizardForm.Handle);
end;

procedure InitializeUninstallProgressForm;
begin
  KeepIcon(UninstallProgressForm.Handle);
end;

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

// microG that runs without an app, for notifications of closed apps (AndroDos.Core PushBackground): what Windows starts it
// with is there only while the user wants that. Its files must be free before they are changed or removed; AndroDos starts
// it again when it opens, or Windows at the next sign-in.
const
  RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';

procedure EndBackground;
var
  Command: String;
  ResultCode: Integer;
begin
  if not RegQueryStringValue(HKCU, RunKey, 'AndroDos', Command) or not FileExists(ExpandConstant('{app}\AndroDos.exe')) then Exit;
  Delete(Command, 1, Pos('" ', Command) + 1);  // the program; what stays is its data folder and --background
  StringChangeEx(Command, '--background', '--end-background', True);
  if Exec(ExpandConstant('{app}\AndroDos.exe'), Command, '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
    Log('Background ended: ' + IntToStr(ResultCode));
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  EndBackground;
  Result := '';
end;

// The kinds of address that running apps take back from a browser (AndroDos.Core AppLinks); each goes with its app's end, but
// an app may have ended with the computer.
procedure ForgetLinks;
var
  Kinds: TArrayOfString;
  I: Integer;
begin
  if RegGetValueNames(HKCU, 'Software\AndroDos\Links', Kinds) then
    for I := 0 to GetArrayLength(Kinds) - 1 do
      if (Kinds[I] <> '') and RegValueExists(HKCU, 'Software\Classes\' + Kinds[I], 'AndroDos') then
        RegDeleteKeyIncludingSubkeys(HKCU, 'Software\Classes\' + Kinds[I]);
  RegDeleteKeyIncludingSubkeys(HKCU, 'Software\AndroDos\Links');
  RegDeleteKeyIfEmpty(HKCU, 'Software\AndroDos');
end;

// The words for the file menus: the language the user chose in AndroDos (its settings file, also of an older version,
// which has "he"), else the language of Setup.
function InAndroDosLanguage(Name: String): String;
var
  Saved: AnsiString;
  Settings, Language: String;
begin
  Language := ActiveLanguage;
  if LoadStringFromFile(ExpandConstant('{localappdata}\AndroDos\desktop-ui.json'), Saved) then
  begin
    Settings := String(Saved);
    StringChangeEx(Settings, ' ', '', True);
    if Pos('"Language":"he"', Settings) > 0 then Language := 'he'
    else if Pos('"Language":"en"', Settings) > 0 then Language := 'en'
    else if Pos('"Language":"fr"', Settings) > 0 then Language := 'fr';
  end;
  Result := CustomMessage(Name + '_' + Language);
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
  EndBackground;
  RegDeleteValue(HKCU, RunKey, 'AndroDos');
  ForgetLinks;
  Kinds := ['.apk', '.apks', '.apkm', '.xapk'];
  for I := 0 to GetArrayLength(Kinds) - 1 do
    if RegQueryStringValue(HKCU, 'Software\Classes\' + Kinds[I], '', Kind) and (Kind = 'AndroDos.App') then
      RegDeleteValue(HKCU, 'Software\Classes\' + Kinds[I], '');
end;
