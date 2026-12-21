#define AppName "SpriteEditor"
#define AppVersion "0.2.0-alpha"

[Setup]
AppId={{1A9557C8-7022-4A4D-9194-37F8A8AB9BA4}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=Zarkhatox
AppPublisherURL=https://github.com/Zarkhatox/SpriteEditor
AppSupportURL=https://github.com/Zarkhatox/SpriteEditor/issues
DefaultDirName={autopf}\SpriteEditor
DefaultGroupName=SpriteEditor
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
SetupIconFile=sprite.ico
UninstallDisplayIcon={app}\SpriteEditor.exe
VersionInfoVersion=0.2.0.0
VersionInfoProductVersion=0.2.0.0
OutputDir=dist
OutputBaseFilename=SpriteEditor-v{#AppVersion}-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "french"; MessagesFile: "compiler:Languages\French.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "dist\SpriteEditor.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "CHANGELOG.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "icons-license.txt"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\SpriteEditor"; Filename: "{app}\SpriteEditor.exe"
Name: "{autodesktop}\SpriteEditor"; Filename: "{app}\SpriteEditor.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\SpriteEditor.exe"; Description: "{cm:LaunchProgram,SpriteEditor}"; Flags: nowait postinstall skipifsilent
