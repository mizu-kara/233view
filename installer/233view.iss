; 233view.iss -- Inno Setup script for the 233VIEW installer.
; User-level install ({localappdata}\Programs), zero UAC (PrivilegesRequired=lowest).
; Keep this file PURE ASCII: Inno reads non-UTF8-BOM .iss as ANSI, and the rc/GBk
; newline-swallowing family of traps applies to text parsing everywhere.
;
; Build: tools\make-installer.ps1  (needs Inno Setup 6 = ISCC.exe, not bundled)
; Output: out\233View-<ver>-setup.exe

#define AppName "233VIEW"
#ifndef AppVersion
#define AppVersion "1.0.0"
#endif
#ifndef AppBuild
#define AppBuild "0"
#endif

[Setup]
AppId={{A1B2C3D4-E5F6-4789-9ABC-DEF012345678}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppName}
DefaultDirName={localappdata}\Programs\233View
DefaultGroupName={#AppName}
UninstallDisplayIcon={app}\233View.exe
OutputDir=..\out
OutputBaseFilename=233View-{#AppVersion}-setup
Compression=lzma2/max
SolidCompression=yes
PrivilegesRequired=lowest
ArchitecturesInstallIn64BitMode=x64compatible
DisableProgramGroupPage=yes
WizardStyle=modern

[Languages]
; Inno auto-detects the system UI language (LanguageDetectionMethod=uilanguage by
; default) and picks the matching entry; the first entry is the fallback.
; Chinese .isl files come from jrsoftware/issrc Files/Languages (unofficial but
; maintained there) and MUST be UTF-8 WITH BOM -- without BOM Inno parses them as
; ANSI/936 and every CJK string turns into mojibake (same family as the rc trap).
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "zhcn"; MessagesFile: "languages\ChineseSimplified.isl"
Name: "zhtw"; MessagesFile: "languages\ChineseTraditional.isl"
Name: "ja"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl"

[CustomMessages]
en.CreateDesktopIcon=Create a &desktop shortcut
en.AdditionalIcons=Additional icons:
en.HideTypeOverlay=Hide the system type badge overlay (applies to ALL file types; needs an Explorer restart; the previous value is saved and restored on uninstall)
en.ExplorerIntegration=Explorer integration:
en.RegisterThumb=Register thumbnail extension
en.LaunchApp=Launch 233VIEW
zhcn.CreateDesktopIcon=创建桌面快捷方式(&D)
zhcn.AdditionalIcons=附加图标：
zhcn.HideTypeOverlay=隐藏系统类型角标（对所有文件类型生效；需重启资源管理器；原值会被保存并在卸载时还原）
zhcn.ExplorerIntegration=资源管理器集成：
zhcn.RegisterThumb=注册缩略图扩展
zhcn.LaunchApp=运行 233VIEW
zhtw.CreateDesktopIcon=建立桌面捷徑(&D)
zhtw.AdditionalIcons=其他圖示：
zhtw.HideTypeOverlay=隱藏系統類型角標（對所有檔案類型生效；需重新啟動檔案總管；原值會被儲存並在解除安裝時還原）
zhtw.ExplorerIntegration=檔案總管整合：
zhtw.RegisterThumb=註冊縮圖副檔名
zhtw.LaunchApp=執行 233VIEW
ja.CreateDesktopIcon=デスクトップにショートカットを作成(&D)
ja.AdditionalIcons=その他のアイコン:
ja.HideTypeOverlay=システムの種類バッジを非表示にする（すべてのファイルの種類に適用。エクスプローラーの再起動が必要。元の値は保存され、アンインストール時に復元されます）
ja.ExplorerIntegration=エクスプローラー統合:
ja.RegisterThumb=サムネイル拡張を登録
ja.LaunchApp=233VIEW を起動
it.CreateDesktopIcon=Crea un collegamento sul &desktop
it.AdditionalIcons=Icone aggiuntive:
it.HideTypeOverlay=Nascondi il badge di tipo di sistema (si applica a TUTTI i tipi di file; richiede il riavvio di Esplora file; il valore precedente viene salvato e ripristinato alla disinstallazione)
it.ExplorerIntegration=Integrazione con Esplora file:
it.RegisterThumb=Registra l'estensione miniature
it.LaunchApp=Avvia 233VIEW

[Tasks]
Name: "desktopicon"; \
    Description: "{cm:CreateDesktopIcon}"; \
    GroupDescription: "{cm:AdditionalIcons}"
Name: "showtypeoverlay"; \
    Description: "{cm:HideTypeOverlay}"; \
    GroupDescription: "{cm:ExplorerIntegration}"

[Files]
Source: "..\tools\index-package-logos.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\tools\register-icon-index-task.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\tools\clear-thumb-cache.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\dist\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\233View.exe"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\233View.exe"; Tasks: desktopicon

[Registry]
; Thumbnail provider registration. HKCU ONLY -- the installer is user-level
; (PrivilegesRequired=lowest), and a non-elevated regsvr32 against HKLM fails
; silently at /s (it did: HKLM stayed empty for every install before 2026-12-12).
; Declarative keys also let Inno remove them on uninstall, which regsvr32 never did.
; Keep this list in sync with register-thumb.ps1's $EXTENSIONS.
Root: HKCU; Subkey: "Software\Classes\CLSID\{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; ValueType: string; ValueName: ""; ValueData: "233View Thumbnail Provider"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\CLSID\{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}\InprocServer32"; ValueType: string; ValueName: ""; ValueData: "{app}\233View.Thumb.dll"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\CLSID\{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"
Root: HKCU; Subkey: "Software\Classes\.psd\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.psb\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.ai\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.pdf\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.eps\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.svg\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.png\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.jpg\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.jpeg\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.gif\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.bmp\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.tif\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.tiff\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
; .ico is NOT registered: icon files are the shell's own icons for programs and
; folders, and taking them over stamps a format badge onto other apps' icons.
; Stale .ico / AsepriteFile registrations from older builds are cleaned in
; [Code] only when their default value is OUR CLSID. The {e357...} key is shared
; by every thumbnail handler, so an unconditional deletekey could remove a
; third-party handler.
Root: HKCU; Subkey: "Software\Classes\.heic\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.heif\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.avif\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.jxr\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.wdp\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
; 3D (V2.0)
Root: HKCU; Subkey: "Software\Classes\.fbx\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.glb\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.gltf\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.obj\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.stl\ShellEx\{{e357fccd-a995-4576-b01f-234630154e96}"; ValueType: string; ValueName: ""; ValueData: "{{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"; Flags: uninsdeletekey

; File-type icon (DefaultIcon) for OUR formats only. System formats (png/jpg/...)
; already have thumbnails and icons -- overwriting those would be hostile.
; The .ico files are generated by tools\make-file-icons.ps1 from the SVGs.
Root: HKCU; Subkey: "Software\Classes\.psd\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\icons\psd.ico"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.psb\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\icons\psb.ico"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.ai\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\icons\ai.ico"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.pdf\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\icons\pdf.ico"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.eps\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\icons\eps.ico"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\.svg\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\icons\svg.ico"; Flags: uninsdeletekey

[Run]
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; Parameters: "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File ""{app}\index-package-logos.ps1"""; Flags: runhidden; StatusMsg: "Refreshing package icon index..."
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; Parameters: "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File ""{app}\register-icon-index-task.ps1"" -Directory ""{app}"""; Flags: runhidden; StatusMsg: "Scheduling package icon index refresh..."
; One-time legacy migration. The marker is written only after cache files are removed.
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; \
    Parameters: "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File ""{app}\clear-thumb-cache.ps1"""; \
    Flags: runhidden; Check: ShouldClearThumbCache
Filename: "{app}\233View.exe"; Description: "{cm:LaunchApp}"; \
    Flags: postinstall skipifsilent nowait
[UninstallRun]
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; \
    Parameters: "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File ""{app}\register-icon-index-task.ps1"" -Directory ""{app}"" -Unregister"; \
    Flags: runhidden; RunOnceId: "RemoveIndexRefreshTask"
; dllhost keeps the thumb DLL loaded -- close the surrogates holding it first,
; otherwise the uninstaller cannot delete the file (docs/02 P2 trap).
Filename: "powershell.exe"; \
    Parameters: "-NoProfile -Command ""Get-Process dllhost -ErrorAction SilentlyContinue | ForEach-Object {{ try {{ if ($_.Modules | Where-Object ModuleName -like '*View.Thumb*') {{ Stop-Process -Id $_.Id -Force }} }} catch {{}} }}"""; \
    Flags: runhidden; RunOnceId: "KillDllHostSurrogates"
; Registration is removed by [Registry]'s uninsdeletekey flags, not regsvr32.
[UninstallDelete]
Type: files; Name: "{app}\package-logos.sha256"
Type: files; Name: "{app}\clear-thumb-cache.ps1"
; User data is removed only in CurUninstallStepChanged, after the interactive
; keep/delete decision. [UninstallDelete] runs without that guard on /SILENT.
[Code]
var
ClearThumbCache: Boolean;
PreserveUserData: Boolean;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  OldUninstallLog: string;
  OldUninstallExe: string;
begin
  Result := '';
  // Old 2.1.2 uninstall logs contained unconditional user-data delete entries.
  // Inno normally appends to that log on upgrade, which would bypass the new
  // keep/delete prompt. Drop only the old uninstaller payload so this upgrade
  // starts a fresh log; the new setup recreates both files below.
  OldUninstallLog := ExpandConstant('{app}\unins000.dat');
  OldUninstallExe := ExpandConstant('{app}\unins000.exe');
  if FileExists(OldUninstallLog) then begin
    DeleteFile(OldUninstallExe);
    DeleteFile(OldUninstallLog);
  end;
end;

function InitializeSetup(): Boolean;
var
  PreviousVersion: string;
  PreviousUninstallString: string;
  PreviousInstalledBuild: string;
  UninstallRecordFound: Boolean;
begin
  // AppId is stable across releases. Inno's uninstall registration is present
  // for a previous per-user install, absent on first install and after uninstall.
  PreviousInstalledBuild := '';
  UninstallRecordFound := RegQueryStringValue(HKCU,
    'Software\Microsoft\Windows\CurrentVersion\Uninstall\{A1B2C3D4-E5F6-4789-9ABC-DEF012345678}_is1',
    'DisplayVersion', PreviousVersion);
  if not UninstallRecordFound then begin
    UninstallRecordFound := RegQueryStringValue(HKCU,
      'Software\Microsoft\Windows\CurrentVersion\Uninstall\{A1B2C3D4-E5F6-4789-9ABC-DEF012345678}_is1',
      'UninstallString', PreviousUninstallString);
  end;
  if not UninstallRecordFound then begin
    ClearThumbCache := False;
    Result := True;
    Exit;
  end;
  if RegQueryStringValue(HKCU, 'Software\233View\InstallData',
       'InstalledBuild', PreviousInstalledBuild) then begin
    // A stable marker survives later build changes and suppresses legacy-only
    // cache migration on every subsequent upgrade. Pending states can retry.
    if PreviousInstalledBuild = 'migrated-package-icon-badge-v1' then
      ClearThumbCache := False
    else if Pos('pending-', PreviousInstalledBuild) = 1 then
      ClearThumbCache := True
    else if PreviousInstalledBuild = '{#AppBuild}' then
      ClearThumbCache := False
    else
      ClearThumbCache := True;
  end else begin
    // Older 2.1.2 builds did not write InstallData at all. Any prior uninstall
    // record without the new build state must run the migration once, including
    // a same-version repack and a repair install.
    ClearThumbCache := True;
  end;
  ClearThumbCache := ClearThumbCache and not FileExists(
    ExpandConstant('{localappdata}\233View\cache-migration-package-icon-badge-v1.done'));
  Result := True;
end;

function ShouldClearThumbCache: Boolean;
begin
  Result := ClearThumbCache;
end;

function InitializeUninstall(): Boolean;
begin
  // Keep user data by default, including silent uninstall; interactive users may opt in to cleanup.
  PreserveUserData := True;
  if not UninstallSilent then
    PreserveUserData := MsgBox('Keep 233VIEW settings and cache?', mbConfirmation,
                               MB_YESNO or MB_DEFBUTTON1) = IDYES;
  Result := True;
end;

// Remove a ShellEx handler only when its default value is our CLSID.
// {e357fccd-a995-4576-b01f-234630154e96} is the shared IThumbnailProvider GUID,
// so an unconditional key deletion would also remove third-party handlers.
procedure RemoveStaleOwnHandler(ClassKey: string);
var
  Key: string;
  Cur: string;
begin
  Key := 'Software\Classes\' + ClassKey +
         '\ShellEx\{e357fccd-a995-4576-b01f-234630154e96}';
  if RegQueryStringValue(HKCU, Key, '', Cur) then
    if CompareText(Cur, '{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}') = 0 then
      RegDeleteKeyIncludingSubkeys(HKCU, Key);
end;

// Preserve ShowTypeOverlay state across upgrades and user-setting task changes.
procedure CurStepChanged(CurStep: TSetupStep);
var
  Root: string;
  HadOverlayValue: Boolean;
  OriginalOverlayValue: Cardinal;
  ManagedOverlay: Cardinal;
  InstalledBuild: string;
  HasInstalledBuild: Boolean;
begin
  if CurStep = ssInstall then begin
    RemoveStaleOwnHandler('.ico');
    RemoveStaleOwnHandler('AsepriteFile');
    Root := 'Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced';
    if WizardIsTaskSelected('showtypeoverlay') then begin
      if not (RegQueryDWordValue(HKCU, 'Software\233View\OverlayBackup',
                                 'Managed', ManagedOverlay) and (ManagedOverlay <> 0)) then begin
        HadOverlayValue := RegQueryDWordValue(HKCU, Root, 'ShowTypeOverlay', OriginalOverlayValue);
        RegWriteDWordValue(HKCU, 'Software\233View\OverlayBackup',
                           'HadValue', Ord(HadOverlayValue));
        if HadOverlayValue then
          RegWriteDWordValue(HKCU, 'Software\233View\OverlayBackup',
                             'Original', OriginalOverlayValue);
        RegWriteDWordValue(HKCU, 'Software\233View\OverlayBackup', 'Managed', 1);
      end;
      RegWriteDWordValue(HKCU, Root, 'ShowTypeOverlay', 0);
    end;
  end;
  if CurStep = ssPostInstall then begin
    HasInstalledBuild := RegQueryStringValue(HKCU, 'Software\233View\InstallData',
      'InstalledBuild', InstalledBuild);
    if not ClearThumbCache then begin
      if HasInstalledBuild then begin
        if InstalledBuild = 'migrated-package-icon-badge-v1' then
          RegWriteStringValue(HKCU, 'Software\233View\InstallData',
                              'InstalledBuild', InstalledBuild)
        else if Pos('pending-', InstalledBuild) <> 1 then
          RegWriteStringValue(HKCU, 'Software\233View\InstallData',
                              'InstalledBuild', '{#AppBuild}');
      end else begin
        RegWriteStringValue(HKCU, 'Software\233View\InstallData',
                            'InstalledBuild', '{#AppBuild}');
      end;
    end else begin
      RegWriteStringValue(HKCU, 'Software\233View\InstallData',
                          'InstalledBuild', 'pending-{#AppBuild}');
    end;
  end;
end;

// Remove the default-app registration leftovers that Settings -> Default program may have created.
// We never touch FileExts UserChoice: that is owned by Windows and the user.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Root: string;
  ManagedOverlay: Cardinal;
  HadOverlayValue: Cardinal;
  OriginalOverlayValue: Cardinal;
begin
  if CurUninstallStep = usPostUninstall then begin
    RemoveStaleOwnHandler('.ico');
    RemoveStaleOwnHandler('AsepriteFile');
    Root := 'Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced';
    if RegQueryDWordValue(HKCU, 'Software\233View\OverlayBackup',
                          'Managed', ManagedOverlay) and (ManagedOverlay <> 0) then begin
      if RegQueryDWordValue(HKCU, 'Software\233View\OverlayBackup',
                            'HadValue', HadOverlayValue) and (HadOverlayValue <> 0) and
         RegQueryDWordValue(HKCU, 'Software\233View\OverlayBackup',
                            'Original', OriginalOverlayValue) then
        RegWriteDWordValue(HKCU, Root, 'ShowTypeOverlay', OriginalOverlayValue)
      else
        RegDeleteValue(HKCU, Root, 'ShowTypeOverlay');
      RegDeleteKeyIncludingSubkeys(HKCU, 'Software\233View\OverlayBackup');
    end;
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\233View\InstallData');
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\233View\CacheMigration');
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\233View\UninstallData');
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\Classes\233VIEW.Image');
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\Classes\Applications\233View.exe');
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\233VIEW\Capabilities');
    RegDeleteValue(HKCU, 'Software\RegisteredApplications', '233VIEW');
    RegDeleteKeyIfEmpty(HKCU, 'Software\233VIEW');
    if not PreserveUserData then begin
      DelTree(ExpandConstant('{localappdata}\233View'), True, True, True);
      DelTree(ExpandConstant('{localappdata}\cache\233View'), True, True, True);
      DelTree(ExpandConstant('{userappdata}\233View'), True, True, True);
    end;
  end;
end;
