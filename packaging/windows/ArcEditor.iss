#ifndef PayloadDir
  #error PayloadDir must name a prepared ArcEditor payload
#endif
#ifndef OutputDir
  #error OutputDir must name a new output directory
#endif
#ifndef AppVersion
  #define AppVersion "0.1.2"
#endif

[Setup]
AppId={{E894FC1D-24E1-48AB-B312-178731CF8BD7}
AppName=ArcEditor
AppVersion={#AppVersion}
AppPublisher=ArcEngine Project
DefaultDirName={code:DefaultInstallDirectory}
DefaultGroupName=ArcEditor
DisableProgramGroupPage=yes
DisableDirPage=no
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#OutputDir}
OutputBaseFilename=ArcEditor-{#AppVersion}-windows-x64-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\Release\ArcEditor.exe
Uninstallable=not IsPortable
CreateUninstallRegKey=not IsPortable
CloseApplications=no
RestartApplications=no
SetupLogging=yes
UsePreviousTasks=no

[Languages]
Name: "zh_CN"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "startmenu"; Description: "{cm:StartMenuTask}"; Flags: unchecked; Check: not IsPortable

[Files]
Source: "{#PayloadDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{app}\ArcEditor"; Filename: "{app}\Release\ArcEditor.exe"; WorkingDir: "{app}"
Name: "{autoprograms}\ArcEditor\ArcEditor"; Filename: "{app}\Release\ArcEditor.exe"; WorkingDir: "{app}"; Tasks: startmenu
Name: "{autoprograms}\ArcEditor\Uninstall ArcEditor"; Filename: "{uninstallexe}"; Tasks: startmenu

[CustomMessages]
zh_CN.StartMenuTask=创建开始菜单快捷方式（使用 Windows 的开始菜单目录）
en.StartMenuTask=Create Start menu shortcuts (uses the Windows Start menu directory)

[Code]
function DefaultInstallDirectory(Param: String): String;
var
  Base: String;
begin
  Base := GetEnv('LOCALAPPDATA');
  if Base = '' then
  begin
    try
      Base := ExpandConstant('{localappdata}');
    except
      Base := '';
    end;
  end;
  if Base = '' then
    Base := ExpandConstant('{src}');
  Result := AddBackslash(Base) + 'Programs\ArcEditor';
end;

function IsPortable: Boolean;
begin
  Result := ExpandConstant('{param:PORTABLE|0}') = '1';
end;
