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
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; \
    Description: "Create a &desktop shortcut"; \
    GroupDescription: "Additional icons:"
Name: "showtypeoverlay"; \
    Description: "Hide the system type badge overlay (applies to ALL file types; needs an Explorer restart; the previous value is saved and restored on uninstall)"; \
    GroupDescription: "Explorer integration:"

[Files]
Source: "..\dist\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\233View.exe"
Name: "{group}\Uninstall {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\233View.exe"; Tasks: desktopicon

[Run]
Filename: "regsvr32.exe"; Parameters: "/s ""{app}\233View.Thumb.dll"""; Flags: runhidden; \
    Description: "Register thumbnail extension"
Filename: "{app}\233View.exe"; Description: "Launch 233VIEW"; \
    Flags: postinstall skipifsilent nowait

[UninstallRun]
; dllhost keeps the thumb DLL loaded -- close the surrogates holding it first,
; otherwise the uninstaller cannot delete the file (docs/02 P2 trap).
Filename: "powershell.exe"; \
    Parameters: "-NoProfile -Command ""Get-Process dllhost -ErrorAction SilentlyContinue | ForEach-Object {{ try {{ if ($_.Modules | Where-Object ModuleName -like '*View.Thumb*') {{ Stop-Process -Id $_.Id -Force }} }} catch {{}} }}"""; \
    Flags: runhidden; RunOnceId: "KillDllHostSurrogates"
Filename: "regsvr32.exe"; Parameters: "/u /s ""{app}\233View.Thumb.dll"""; Flags: runhidden; RunOnceId: "UnregThumb"

[UninstallDelete]
; clean uninstall also removes settings and cache (docs/05 S8 item: clean uninstall)
Type: filesandordirs; Name: "{localappdata}\233View"
Type: filesandordirs; Name: "{userappdata}\233View"

[Code]
// Before we touch ShowTypeOverlay, save the original value (including "was not
// set") into Software\233View\UninstallData so uninstall can restore it exactly.
procedure CurStepChanged(CurStep: TSetupStep);
var
  Root: string;
  HadOld: Boolean;
  OldVal: Cardinal;
begin
  if CurStep = ssInstall then begin
    Root := 'Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced';
    HadOld := RegQueryDWordValue(HKCU, Root, 'ShowTypeOverlay', OldVal);
    RegWriteDWordValue(HKCU, 'Software\233View\UninstallData', 'HadShowTypeOverlay', Ord(HadOld));
    if HadOld then
      RegWriteDWordValue(HKCU, 'Software\233View\UninstallData', 'ShowTypeOverlayOld', OldVal);
    if WizardIsTaskSelected('showtypeoverlay') then
      RegWriteDWordValue(HKCU, Root, 'ShowTypeOverlay', 0);
  end;
end;

// Restore ShowTypeOverlay exactly (value or absence), then remove the default-app
// registration leftovers that Settings -> Default program may have created.
// We never touch FileExts UserChoice: that is owned by Windows and the user.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Root: string;
  HadOld: Boolean;
  OldVal: Cardinal;
begin
  if CurUninstallStep = usPostUninstall then begin
    Root := 'Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced';
    HadOld := RegQueryDWordValue(HKCU, 'Software\233View\UninstallData',
                                 'HadShowTypeOverlay', OldVal) and (OldVal <> 0);
    if HadOld and RegQueryDWordValue(HKCU, 'Software\233View\UninstallData',
                                     'ShowTypeOverlayOld', OldVal) then
      RegWriteDWordValue(HKCU, Root, 'ShowTypeOverlay', OldVal)
    else
      RegDeleteValue(HKCU, Root, 'ShowTypeOverlay');
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\233View\UninstallData');

    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\Classes\233VIEW.Image');
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\Classes\Applications\233View.exe');
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\233VIEW\Capabilities');
    RegDeleteValue(HKCU, 'Software\RegisteredApplications', '233VIEW');
    RegDeleteKeyIfEmpty(HKCU, 'Software\233VIEW');
  end;
end;
