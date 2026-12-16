[Setup]
AppId=VoxRack
AppName=VoxRack
AppVersion={#AppVersion}
AppPublisher=VoxRack
AppPublisherURL=https://voxrack.qzai.org/
AppUpdatesURL=https://voxrack.qzai.org/#download
VersionInfoVersion={#AppVersion}
DefaultDirName={localappdata}\Programs\VoxRack
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
DisableProgramGroupPage=yes
DisableDirPage=auto
WizardStyle=modern
SetupIconFile=..\..\dist\VoxRack.ico
UninstallDisplayIcon={app}\VoxRack.exe
OutputDir=..\..\dist
OutputBaseFilename=VoxRack-Setup
Compression=lzma2
SolidCompression=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "chinesesimplified"; MessagesFile: "..\..\dist\ChineseSimplified.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "..\..\dist\win-staging\VoxRack.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\dist\win-staging\voxrack-cli.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\dist\win-staging\vr*-LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{userprograms}\VoxRack"; Filename: "{app}\VoxRack.exe"; WorkingDir: "{app}"
Name: "{userdesktop}\VoxRack"; Filename: "{app}\VoxRack.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\VoxRack.exe"; Description: "{cm:LaunchProgram,VoxRack}"; Flags: postinstall nowait skipifsilent
