#define AppVersion "0.1.0"
[Setup]
AppId={{9C916701-CC7B-42B4-A0DD-045035A52153}
AppName=AndroDos
AppVersion={#AppVersion}
AppPublisher=AndroDos
AppPublisherURL=https://github.com/4pdara/androdos
DefaultDirName={localappdata}\Programs\AndroDos
DefaultGroupName=AndroDos
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\artifacts
OutputBaseFilename=AndroDos-Setup-0.1.0-alpha.1-x64
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\AndroDos.exe
[Files]
Source: "..\artifacts\desktop\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
[Icons]
Name: "{group}\AndroDos"; Filename: "{app}\AndroDos.exe"
[Run]
Filename: "{app}\AndroDos.exe"; Description: "Open AndroDos"; Flags: nowait postinstall skipifsilent
