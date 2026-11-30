; Inno Setup script: installs the Master Blaster VST3 into the standard
; C:\Program Files\Common Files\VST3 folder, with an uninstaller in Apps & features.
; Built in CI with:  iscc /DAppVersion=1.3.0 /DSourceVst3=<path to Master Blaster.vst3> /DOutputDir=<dir> MasterBlaster.iss

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
AppId={{6E0B7C1E-3C55-4D8A-9C2B-5A1F4E7D9B21}
AppName=Master Blaster
AppVersion={#AppVersion}
AppPublisher=Master Blaster
DefaultDirName={commonpf64}\Master Blaster
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir={#OutputDir}
OutputBaseFilename=Master Blaster {#AppVersion} Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=Master Blaster {#AppVersion}

[Files]
Source: "{#SourceVst3}\*"; DestDir: "{commoncf64}\VST3\Master Blaster.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs

[UninstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\Master Blaster.vst3"

[Messages]
FinishedLabel=Master Blaster is installed. Restart your music app (DAW) and rescan plugins if it doesn't appear straight away.
