; The installer (Inno Setup 6): iscc /DVersion=0.1.1 packaging\windows\qroku.iss, with the app and its DLLs in dist\.
; Installs for the current user, so it needs no administrator. Uninstalling leaves the notes where they are.
[Setup]
AppId=io.github.anifyuli.qroku
AppName=Qroku Calmnote
AppVersion={#Version}
AppPublisher=Anifyuli
AppPublisherURL=https://github.com/Anifyuli/qroku
DefaultDirName={autopf}\Qroku Calmnote
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
LicenseFile=..\..\LICENSE
SetupIconFile=qroku.ico
UninstallDisplayIcon={app}\qroku.exe
WizardStyle=modern
OutputDir=..\..
OutputBaseFilename=Qroku_Calmnote-{#Version}-x64-setup

[Tasks]
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[InstallDelete]
; What an older version brought along
Type: filesandordirs; Name: "{app}\qml"

[Files]
Source: "..\..\dist\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{autoprograms}\Qroku Calmnote"; Filename: "{app}\qroku.exe"
Name: "{autodesktop}\Qroku Calmnote"; Filename: "{app}\qroku.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\qroku.exe"; Description: "{cm:LaunchProgram,Qroku Calmnote}"; Flags: nowait postinstall skipifsilent
