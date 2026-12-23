#define AppVersion "0.2.0-beta.10"
; One Setup for the manager and the engine: when EngineSetup is defined (the
; pinned, CI-signed engine installer, see windows.yml), it is unpacked to {tmp}
; and run silently after the manager is installed; uninstalling AndroDos runs
; the engine's uninstaller silently, which keeps the apps' data.
[Setup]
AppId={{9C916701-CC7B-42B4-A0DD-045035A52153}
AppName=AndroDos
AppVersion={#AppVersion}
VersionInfoVersion=0.2.0.10
AppPublisher=AndroDos
AppPublisherURL=https://github.com/4pdara/androdos
AppCopyright=© 2026 AndroDos. כל הזכויות שמורות.
DefaultDirName={localappdata}\Programs\AndroDos
DefaultGroupName=AndroDos
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\artifacts
OutputBaseFilename=AndroDos-Setup-0.2.0-beta.10-x64
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\AndroDos.exe
SetupIconFile=..\src\AndroDos.Desktop\Assets\AndroDos.ico
[Files]
Source: "..\artifacts\desktop\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
#ifdef EngineSetup
Source: "{#EngineSetup}"; DestDir: "{tmp}"; DestName: "AndroDos-Engine-Setup.exe"; Flags: deleteafterinstall
#endif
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
