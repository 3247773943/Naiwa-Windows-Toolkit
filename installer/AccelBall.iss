; 书写晴天·加速球 v1.1.0.0 安装脚本
; 用 Inno Setup 6 编译；输出到 ..\dist\安装包
#define MyAppName "书写晴天·加速球"
#define MyAppVersion "1.1.0.0"
#define MyAppPublisher "书写晴天"
#define MyAppURL "https://gitee.com/sxqtsxqt/accelerating-ball"
#define MyAppExeName "AccelBallQt.exe"

[Setup]
AppId={{6D3A6C2E-7B4F-4D2A-8E9A-3F1C5B7D9E20}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}/releases
DefaultDirName={autopf}\AccelBall
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline
OutputDir=..\dist\安装包
OutputBaseFilename=AccelBall-Setup-v{#MyAppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
CloseApplications=yes
RestartApplications=no
UninstallDisplayIcon={app}\{#MyAppExeName}
VersionInfoVersion=1.1.0.0
VersionInfoCompany={#MyAppPublisher}
VersionInfoDescription={#MyAppName} 安装程序
VersionInfoProductName={#MyAppName}
VersionInfoProductVersion={#MyAppVersion}
SetupLogging=yes

[Languages]
Name: "chinesesimplified"; MessagesFile: "ChineseSimplified.isl"

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "附加任务："; Flags: checkedonce
Name: "service"; Description: "安装深度加速服务（推荐，需要管理员权限）"; GroupDescription: "附加任务："; Flags: checkedonce

[Files]
Source: "..\build\package\*"; DestDir: "{app}"; Excludes: "userdata\*"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\卸载 {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Parameters: "--install-service"; StatusMsg: "正在注册深度加速服务..."; Flags: runhidden waituntilterminated; Tasks: service; Check: IsAdminInstallMode
Filename: "{app}\{#MyAppExeName}"; Description: "启动 {#MyAppName}"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{app}\{#MyAppExeName}"; Parameters: "--uninstall-service"; Flags: runhidden waituntilterminated; RunOnceId: "RemoveAccelBallService"; Check: IsAdminInstallMode
