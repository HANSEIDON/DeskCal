[Setup]
AppId={{8F6E2B3D-9C4A-4D7E-A12B-3F5C8D9E0A1B}
AppName=DeskCal
AppVersion=2.0.0
AppPublisher=HANSEIDON
AppPublisherURL=https://github.com/HANSEIDON/DeskCal
AppSupportURL=https://github.com/HANSEIDON/DeskCal/issues
DefaultDirName={autopf}\DeskCal
DefaultGroupName=DeskCal
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
OutputDir=..\dist
OutputBaseFilename=DeskCal-2.0.0-Setup
SetupIconFile=..\src\deskcal.ico
UninstallDisplayIcon={app}\DeskCal.exe
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "..\dist\DeskCal\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\DeskCal"; Filename: "{app}\DeskCal.exe"
Name: "{autodesktop}\DeskCal"; Filename: "{app}\DeskCal.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\DeskCal.exe"; Description: "{cm:LaunchProgram,DeskCal}"; Flags: nowait postinstall skipifsilent
