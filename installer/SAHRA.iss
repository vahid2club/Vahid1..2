; Inno Setup script: builds "VAHID-Arranger-Setup.exe"
#define AppName "VAHID Arranger"
#define Build "..\build\PersaArp_artefacts\Release"

[Setup]
AppId={{7C3B1C52-8E7B-4C55-9C0B-5A4A2D6E9F31}
AppName={#AppName}
AppVersion=1.2
AppPublisher=MyStudio
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
UninstallDisplayIcon={app}\{#AppName}.exe
OutputDir=output
OutputBaseFilename=VAHID-Arranger-Setup
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
SetupIconFile=sahra.ico

[Types]
Name: "full"; Description: "Application and VST3 plug-in"
Name: "custom"; Description: "Choose"; Flags: iscustom

[Components]
Name: "app"; Description: "VAHID Arranger application"; Types: full custom; Flags: fixed
Name: "vst3"; Description: "VST3 plug-in (for your DAW)"; Types: full

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"

[InstallDelete]
; older plug-in names would show up twice in the DAW
Type: filesandordirs; Name: "{commoncf64}\VST3\SAHRA ARP.vst3"; Components: vst3
Type: filesandordirs; Name: "{commoncf64}\VST3\SAHARA ARRANGER.vst3"; Components: vst3

; the previous name
Type: filesandordirs; Name: "{commoncf64}\VST3\SAHRA ARRANGER.vst3"; Components: vst3
Type: files; Name: "{app}\SAHRA ARRANGER.exe"
Type: files; Name: "{autodesktop}\SAHRA ARRANGER.lnk"
Type: filesandordirs; Name: "{autoprograms}\SAHRA ARRANGER"

[Files]
Source: "sahra.ico"; DestDir: "{app}"; Flags: ignoreversion; Components: app
Source: "{#Build}\Standalone\{#AppName}.exe"; DestDir: "{app}"; Flags: ignoreversion; Components: app
Source: "{#Build}\VST3\{#AppName}.vst3\*"; DestDir: "{commoncf64}\VST3\{#AppName}.vst3"; Flags: ignoreversion recursesubdirs; Components: vst3

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppName}.exe"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppName}.exe"; IconFilename: "{app}\sahra.ico"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppName}.exe"; Description: "Start {#AppName}"; Flags: nowait postinstall skipifsilent
