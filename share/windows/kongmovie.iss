#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifndef StageDir
  #define StageDir "..\..\dist\KongMovie-windows-x64"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\dist"
#endif
#ifndef AppIconFile
  #define AppIconFile "..\..\build-windows\KongMovie.ico"
#endif

[Setup]
AppId={{8F2D94D4-6B3C-4E12-A53E-9C3B5F7A1108}
AppName=KongMovie
AppVersion={#AppVersion}
AppPublisher=KongMovie
DefaultDirName={autopf}\KongMovie
DefaultGroupName=KongMovie
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
OutputDir={#OutputDir}
OutputBaseFilename=KongMovie-{#AppVersion}-windows-x64-setup
SetupIconFile={#AppIconFile}
UninstallDisplayIcon={app}\KongMovie.exe
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
ChangesAssociations=yes

[Languages]
#ifdef HasKoreanIsl
Name: "korean"; MessagesFile: "compiler:Languages\Korean.isl"
#endif
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\KongMovie"; Filename: "{app}\KongMovie.exe"
Name: "{group}\{cm:UninstallProgram,KongMovie}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\KongMovie"; Filename: "{app}\KongMovie.exe"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.fountain"; ValueType: string; ValueName: ""; ValueData: "KongMovie.Fountain"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\KongMovie.Fountain"; ValueType: string; ValueName: ""; ValueData: "Fountain Screenplay"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\KongMovie.Fountain\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\KongMovie.exe,0"
Root: HKA; Subkey: "Software\Classes\KongMovie.Fountain\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\KongMovie.exe"" ""%1"""

[Run]
Filename: "{app}\KongMovie.exe"; Description: "{cm:LaunchProgram,KongMovie}"; Flags: nowait postinstall skipifsilent
