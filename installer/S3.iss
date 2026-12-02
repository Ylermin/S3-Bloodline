#define MyVersion "0.1.3"
[Setup]
AppId=S3-Bloodline-SandBar
AppName=S3 - Bloodline
AppVersion={#MyVersion}
AppPublisher=S3 contributors
DefaultDirName={localappdata}\S3-Bloodline
DefaultGroupName=S3 - Bloodline
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename=S3-v{#MyVersion}-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=S3 - Bloodline (package only)
[Files]
Source: "..\dist\portable\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
[Icons]
Name: "{group}\Readme and instructions"; Filename: "{app}\README.md"
[Run]
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy RemoteSigned -NoExit -File ""{app}\Install-Mod.ps1"""; Description: "Install S3 into the VIctory mods folder (close the game first)"; Flags: postinstall unchecked nowait skipifsilent
