; 奶娃工作台 Inno Setup 6 安装脚本
; 先运行 build-portable.ps1，把 dist\NaiwaWorkbench 准备好，再用 ISCC 编译本文件。
#define MyAppName "奶娃工作台"
#define MyAppVersion "1.0.0.5"
#define MyAppPublisher "书写晴天"
#define MyAppExeName "NaiwaWorkbench.exe"

[Setup]
AppId={{B1C4F0D2-4E8A-4A3B-9C1D-7E2F5A6B8C90}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\NaiwaWorkbench
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist\Setup
OutputBaseFilename=NaiwaWorkbench-{#MyAppVersion}-setup
SetupIconFile=..\assets\naiva-icon.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
VersionInfoVersion={#MyAppVersion}
VersionInfoCompany={#MyAppPublisher}
VersionInfoDescription=奶娃工作台安装程序
VersionInfoProductName={#MyAppName}

[Languages]
Name: "chinesesimplified"; MessagesFile: ".\ChineseSimplified.isl"

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "附加任务："
Name: "deepservice"; Description: "安装深度加速服务"; GroupDescription: "附加任务："

[Files]
Source: "..\dist\NaiwaWorkbench\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "portable.flag,data\*,data\*\*"

[Dirs]
Name: "{app}\录像\投屏录像"; Permissions: users-modify

[Icons]
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\卸载 {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{userdesktop}\加速球"; Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"; IconFilename: "{app}\{#MyAppExeName}"; Check: OldUserShortcutExists; Flags: uninsneveruninstall
Name: "{commondesktop}\加速球"; Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"; IconFilename: "{app}\{#MyAppExeName}"; Check: OldCommonShortcutExists; Flags: uninsneveruninstall
Name: "{userprograms}\加速球\加速球"; Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"; IconFilename: "{app}\{#MyAppExeName}"; Check: OldUserGroupShortcutExists; Flags: uninsneveruninstall
Name: "{commonprograms}\加速球\加速球"; Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"; IconFilename: "{app}\{#MyAppExeName}"; Check: OldCommonGroupShortcutExists; Flags: uninsneveruninstall

[Run]
Filename: "{app}\{#MyAppExeName}"; Parameters: "--install-service"; StatusMsg: "正在安装深度加速服务…"; Flags: runhidden waituntilterminated; Tasks: deepservice
Filename: "{app}\{#MyAppExeName}"; Description: "启动 {#MyAppName}"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{app}\{#MyAppExeName}"; Parameters: "--uninstall-service"; Flags: runhidden waituntilterminated; RunOnceId: "RemoveNaiwaBoostService"

[Code]
function OldUserShortcutExists: Boolean;
begin
  Result := FileExists(ExpandConstant('{userdesktop}\加速球.lnk'));
end;

function OldCommonShortcutExists: Boolean;
begin
  Result := FileExists(ExpandConstant('{commondesktop}\加速球.lnk'));
end;

function OldUserGroupShortcutExists: Boolean;
begin
  Result := FileExists(ExpandConstant('{userprograms}\加速球\加速球.lnk'));
end;

function OldCommonGroupShortcutExists: Boolean;
begin
  Result := FileExists(ExpandConstant('{commonprograms}\加速球\加速球.lnk'));
end;

// 提醒（安装包）：安装器本身不删旧版 AccelBallBoost；工作台在没装新服务时会复用它在跑的管道。
// 要彻底清掉旧版，先运行 packaging\清理旧加速球.cmd；卸载只移除新服务。
