; ============================================================================
;  installer.iss  -  BeatWeaver 安装程序脚本（Inno Setup 6）
;  ---------------------------------------------------------------------------
;  用法：
;    "C:\Users\<user>\AppData\Local\Programs\Inno Setup 6\ISCC.exe" installer.iss
;
;  产物：dist\BeatWeaver-Setup-1.0.0.exe
;
;  【安装内容】
;    BeatWeaver.exe     图形界面（主程序）
;    BeatWeaverCLI.exe  命令行版
;    Qt6 运行库 + 平台插件（windeployqt 已部署到项目根目录）
;    文档（README、ADOFAI 格式规范）
;    ffmpeg.exe（用于 mp3 -> ogg 转码，冰与火官方推荐 ogg）
; ============================================================================

#define MyAppName "BeatWeaver"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "yulinLY"
#define MyAppURL "https://github.com/yulinLY/BeatWeaver"
#define MyAppExeName "BeatWeaver.exe"
#define MyAppCliName "BeatWeaverCLI.exe"

[Setup]
AppId={{8F3A2C41-7B5E-4A9D-9C1F-2E6D4B8A3F71}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}

; 默认装到 用户目录 下的 Programs，无需管理员权限
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes

; 输出
OutputDir=dist
OutputBaseFilename=BeatWeaver-Setup-{#MyAppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern

; 64 位程序
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible

; 中文界面
ShowLanguageDialog=auto

; 安装程序图标（没有就注释掉）
SetupIconFile=app.ico
UninstallDisplayIcon={app}\{#MyAppExeName}

; 权限：普通用户即可安装（因为装到用户目录）
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog

[Languages]
; 官方包没有内置简体中文，用英文界面 + 中文的自定义提示
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "associateadofai"; Description: "关联 .adofai 谱面文件（可选）"; GroupDescription: "文件关联："; Flags: unchecked

[Files]
; ---- 主程序 ----
Source: "BeatWeaver.exe";      DestDir: "{app}"; Flags: ignoreversion
Source: "BeatWeaverCLI.exe";   DestDir: "{app}"; Flags: ignoreversion

; ---- Qt6 运行库（windeployqt 自动部署的 DLL）----
Source: "*.dll";               DestDir: "{app}"; Flags: ignoreversion

; ---- Qt 插件目录 ----
Source: "platforms\*";         DestDir: "{app}\platforms";         Flags: ignoreversion recursesubdirs createallsubdirs
Source: "styles\*";            DestDir: "{app}\styles";            Flags: ignoreversion recursesubdirs createallsubdirs
Source: "imageformats\*";      DestDir: "{app}\imageformats";      Flags: ignoreversion recursesubdirs createallsubdirs
Source: "tls\*";               DestDir: "{app}\tls";               Flags: ignoreversion recursesubdirs createallsubdirs
Source: "networkinformation\*"; DestDir: "{app}\networkinformation"; Flags: ignoreversion recursesubdirs createallsubdirs

; ---- ffmpeg（音频转码用；找不到就跳过，程序会退化为不转码）----
Source: "vendor\ffmpeg.exe";   DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "vendor\*.dll";        DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist

; ---- 文档 ----
Source: "README.md";           DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "docs\ADOFAI_FORMAT.md"; DestDir: "{app}\docs"; Flags: ignoreversion skipifsourcedoesntexist
Source: "LICENSE";             DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist

; ---- 版本信息 ----
Source: "VERSION.txt";         DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist

[Icons]
Name: "{group}\{#MyAppName}";           Filename: "{app}\{#MyAppExeName}"
Name: "{group}\{#MyAppName} 命令行版";   Filename: "{cmd}"; Parameters: "/k cd /d ""{app}"" && {#MyAppCliName}"; IconFilename: "{app}\{#MyAppCliName}"
Name: "{group}\文档";                   Filename: "{app}\README.md"
Name: "{group}\卸载 {#MyAppName}";       Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}";     Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; Flags: nowait postinstall skipifsilent

[Registry]
; .adofai 文件关联（可选）
Root: HKA; Subkey: "Software\Classes\.adofai"; ValueType: string; ValueName: ""; ValueData: "BeatWeaver.Level"; Flags: uninsdeletevalue; Tasks: associateadofai
Root: HKA; Subkey: "Software\Classes\BeatWeaver.Level"; ValueType: string; ValueName: ""; ValueData: "冰与火之舞谱面"; Flags: uninsdeletekey; Tasks: associateadofai
Root: HKA; Subkey: "Software\Classes\BeatWeaver.Level\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#MyAppExeName},0"; Tasks: associateadofai
Root: HKA; Subkey: "Software\Classes\BeatWeaver.Level\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#MyAppExeName}"" ""%1"""; Tasks: associateadofai

[UninstallDelete]
; 清掉用户数据（可选，注释掉则保留任务记录）
; Type: filesandordirs; Name: "{userappdata}\BeatWeaver"

[Code]
// ---------------------------------------------------------------------------
//  卸载相关
//  ---------------------------------------------------------------------------
//  Inno Setup 会自动生成 unins000.exe（卸载程序），并在
//  「控制面板 → 应用和功能」里注册 "BeatWeaver"。
//
//  卸载时会自动删除：
//    · 安装目录下的所有文件（[Files] 里列出的）
//    · 开始菜单快捷方式（[Icons]）
//    · 注册表项（[Registry]，标了 uninsdeletekey 的）
//
//  【不删除】用户数据（任务记录、AI 配置、主题设置），
//  它们在 %APPDATA%\BeatWeaver\ 下。理由是：
//  用户可能只是重装/升级，删掉重建太麻烦。
//  如果希望彻底清除，在下面 CurUninstallStepChanged 里放开对应代码。

var
  RemoveUserData: Boolean;

function InitializeUninstall(): Boolean;
begin
  Result := True;
  // 卸载时询问是否要一并删除用户数据
  RemoveUserData := MsgBox(
    '是否同时删除你的任务记录、AI 配置和主题设置？' + #13#10 + #13#10 +
    '位置：%APPDATA%\BeatWeaver\BeatWeaver Studio\' + #13#10 + #13#10 +
    '选择「否」则保留这些数据，以后重新安装可以直接接着用。',
    mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  DataDir: String;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    if RemoveUserData then
    begin
      DataDir := ExpandConstant('{userappdata}\BeatWeaver');
      if DirExists(DataDir) then
        DelTree(DataDir, True, True, True);
    end;
  end;
end;
