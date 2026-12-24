; For scripts/setup-icon-windows-probe.py only: a Setup that installs nothing and stops answering Windows, as one that is busy.
[Setup]
AppId=AndroDosIconProbe{#Kind}
AppName=Icon probe {#Kind}
AppVersion=1
DefaultDirName={tmp}\probe
PrivilegesRequired=lowest
Uninstallable=no
OutputDir=..\..\probes
OutputBaseFilename=Probe-{#Kind}
WizardStyle=modern
SetupIconFile=..\..\src\AndroDos.Desktop\Assets\AndroDos.ico
[Code]
procedure Stop(Milliseconds: LongWord); external 'Sleep@kernel32.dll stdcall';
#ifdef ClassIcon
function SetClassLong(Wnd: HWND; Index: Integer; Value: Longint): Longint; external 'SetClassLongW@user32.dll stdcall';
#endif
procedure InitializeWizard;
begin
#ifdef ClassIcon
  SetClassLong(WizardForm.Handle, -14, SendMessage(WizardForm.Handle, $7F, 1, 0));
  SetClassLong(WizardForm.Handle, -34, SendMessage(WizardForm.Handle, $7F, 2, 0));
#endif
end;
#ifdef AtOnce
procedure CurPageChanged(Page: Integer);
begin
  if Page = wpInstalling then begin WizardForm.Show; Stop(14000); end;
end;
#else
procedure CurStepChanged(Step: TSetupStep);
begin
  if Step = ssInstall then begin WizardForm.Update; Sleep(3000); Stop(14000); end;
end;
#endif
