; Inno Setup script for LibreSorb (CI: iscc /DAppVersion=x.y.z packaging\windows\libresorb.iss)
; Installs the deployed folder dist\LibreSorb (program, command line, Qt) per user by default.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
AppId={{8C8697B8-1737-435A-B253-AE5C7D444342}
AppName=LibreSorb
AppVersion={#AppVersion}
AppPublisher=LibreSorb contributors
AppPublisherURL=https://github.com/ohlincha/libresorb
DefaultDirName={autopf}\LibreSorb
DefaultGroupName=LibreSorb
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
OutputDir=..\..\dist
OutputBaseFilename=LibreSorb-{#AppVersion}-Windows-x64-Setup
SetupIconFile=..\..\resources\icon.ico
UninstallDisplayIcon={app}\LibreSorb.exe
LicenseFile=..\..\LICENSE
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "..\..\dist\LibreSorb\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\LibreSorb"; Filename: "{app}\LibreSorb.exe"
Name: "{group}\LibreSorb (simulator, no instrument)"; Filename: "{app}\LibreSorb.exe"; Parameters: "--demo"
Name: "{autodesktop}\LibreSorb"; Filename: "{app}\LibreSorb.exe"; Tasks: desktopicon
