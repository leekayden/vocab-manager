#ifndef MyAppVersion
  #define MyAppVersion "2.0.0"
#endif

[Setup]
AppId={{8E7C4B2A-3D1F-4A9E-9B2C-5F1A2D3E4C6B}}
AppName=Vocabulary Manager
AppVersion={#MyAppVersion}
AppPublisher=Kayden Lee
AppPublisherURL=https://github.com/leekayden/vocab-manager
AppSupportURL=https://github.com/leekayden/vocab-manager/releases
DefaultDirName={autopf}\VocabManager
DefaultGroupName=Vocabulary Manager
DisableProgramGroupPage=yes
LicenseFile=LICENSE
OutputDir=build
OutputBaseFilename=VocabManagerSetup
SetupIconFile=icon.ico
UninstallDisplayIcon={app}\VocabManager.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
CloseApplications=force
RestartApplications=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "VocabManager.exe"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\Vocabulary Manager"; Filename: "{app}\VocabManager.exe"
Name: "{group}\Uninstall Vocabulary Manager"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Vocabulary Manager"; Filename: "{app}\VocabManager.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\VocabManager.exe"; Description: "{cm:LaunchProgram,Vocabulary Manager}"; Flags: nowait postinstall skipifsilent; Check: not WizardSilent
Filename: "{app}\VocabManager.exe"; Flags: nowait skipifnotsilent
