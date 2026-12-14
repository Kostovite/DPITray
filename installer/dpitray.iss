; Inno Setup 6.3 or later. Run through package.ps1, which fills dist\DpiTray.
#ifndef Version
  #define Version "0.0.0"
#endif

[Setup]
AppId={{6F0B2C9E-4D1A-4B7E-9C53-2A8E1D7F4B60}
AppName=DpiTray
AppVersion={#Version}
AppPublisher=Kostovite
AppPublisherURL=https://github.com/Kostovite/DPITray
; Program Files: only administrators can replace a program that runs elevated.
DefaultDirName={autopf}\DpiTray
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=6.1sp1
OutputDir=..\dist
OutputBaseFilename=DpiTray-{#Version}-x64-setup
SetupIconFile=..\assets\app.ico
UninstallDisplayIcon={app}\DpiTray.exe
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=no

[Tasks]
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "..\dist\DpiTray\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\DpiTray"; Filename: "{app}\DpiTray.exe"
Name: "{autodesktop}\DpiTray"; Filename: "{app}\DpiTray.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\DpiTray.exe"; Description: "{cm:LaunchProgram,DpiTray}"; Flags: nowait postinstall skipifsilent shellexec

[UninstallRun]
Filename: "{sys}\schtasks.exe"; Parameters: "/delete /tn DpiTray /f"; Flags: runhidden; RunOnceId: "task"

[UninstallDelete]
Type: files; Name: "{app}\DpiTray.hosts"

[Code]
// Running programs and the loaded WinDivert driver keep files locked.
procedure StopDpiTray;
var
  Code: Integer;
begin
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/f /im DpiTray.exe /im DpiTray.Manager.exe /im goodbyedpi.exe', '', SW_HIDE, ewWaitUntilTerminated, Code);
  Exec(ExpandConstant('{sys}\sc.exe'), 'stop WinDivert', '', SW_HIDE, ewWaitUntilTerminated, Code);
  Sleep(1000);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  StopDpiTray;
  Result := '';
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    StopDpiTray;
end;
