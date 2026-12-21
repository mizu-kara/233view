param(
    [Parameter(Mandatory = $true)][string]$Payload,
    [string]$Target = (Join-Path $env:LOCALAPPDATA 'Programs\233View')
)
$ErrorActionPreference = 'Stop'
function Say([string]$Message) { Write-Host ("[233VIEW] " + $Message) }
function Invoke-Part([string]$Script, [string[]]$Arguments) {
    & powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $Script @Arguments
    if ($LASTEXITCODE -ne 0) { throw ("辅助脚本失败 (" + $LASTEXITCODE + "): " + $Script) }
}
$targetFull = [IO.Path]::GetFullPath($Target).TrimEnd('\')
$localRoot = [IO.Path]::GetFullPath($env:LOCALAPPDATA).TrimEnd('\')
if (-not $targetFull.StartsWith($localRoot + '\', [StringComparison]::OrdinalIgnoreCase) -or $targetFull -eq $localRoot) {
    throw "安装目录必须位于当前用户的 LocalAppData 下：$targetFull"
}
if (@(Get-Process -Name '233View' -ErrorAction SilentlyContinue).Count -gt 0) {
    throw '请先关闭正在运行的 233View，再运行安装程序。'
}
Say "安装目录：$targetFull"
Say '正在检查并释放缩略图宿主…'
foreach ($process in @(Get-Process -Name dllhost -ErrorAction SilentlyContinue)) {
    try {
        $ours = @($process.Modules | Where-Object { $_.ModuleName -like '*View.Thumb*' })
        if ($ours.Count -gt 0) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
    } catch { }
}
Say '正在复制程序文件…'
if (-not (Test-Path -LiteralPath $Payload -PathType Leaf)) { throw "找不到内嵌安装文件：$Payload" }
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root = $targetFull + '\'
[void][IO.Directory]::CreateDirectory($targetFull)
$archive = [IO.Compression.ZipFile]::OpenRead($Payload)
try {
    foreach ($entry in $archive.Entries) {
        if ([String]::IsNullOrEmpty($entry.Name)) { continue }
        $relative = $entry.FullName.Replace('/', '\')
        $destination = [IO.Path]::GetFullPath((Join-Path $targetFull $relative))
        if (-not $destination.StartsWith($root, [StringComparison]::OrdinalIgnoreCase)) { throw "安装包包含非法路径：$relative" }
        if ($entry.FullName -eq 'branding.ini' -and (Test-Path -LiteralPath $destination)) { continue }
        [void][IO.Directory]::CreateDirectory((Split-Path -Parent $destination))
        [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $destination, $true)
    }
} finally { $archive.Dispose() }

$version = '0.0.0'
$build = '0'
$versionFile = Join-Path $targetFull 'version.txt'
if (Test-Path -LiteralPath $versionFile) {
    foreach ($line in Get-Content -LiteralPath $versionFile) {
        if ($line -match '^Version=(.+)$') { $version = $Matches[1].Trim() }
        if ($line -match '^Build=(.+)$') { $build = $Matches[1].Trim() }
    }
}
if ($version -eq '0.0.0') { throw '安装包缺少有效的 version.txt。' }

# The uninstaller must live inside the installed tree so Windows Settings can
# invoke it after the extraction folder has been removed.
foreach ($name in @('uninstall.ps1', 'Uninstall-233View.cmd')) {
    $source = Join-Path $PSScriptRoot $name
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { throw "安装包缺少卸载文件：$name" }
    Copy-Item -LiteralPath $source -Destination (Join-Path $targetFull $name) -Force
}

Say '正在注册资源管理器缩略图…'
Invoke-Part (Join-Path $targetFull 'register-thumb.ps1') @('-Dll', (Join-Path $targetFull '233View.Thumb.dll'))
Say '正在刷新缩略图缓存…'
Invoke-Part (Join-Path $targetFull 'clear-thumb-cache.ps1') @()

try {
    $shell = New-Object -ComObject WScript.Shell
    $programs = [Environment]::GetFolderPath([Environment+SpecialFolder]::Programs)
    $menuDir = Join-Path $programs '233View'
    [void][IO.Directory]::CreateDirectory($menuDir)
    # Remove the old Inno shortcut names before writing the new pair.
    foreach ($oldName in @('Uninstall 233VIEW.lnk', 'Uninstall 233View.lnk')) {
        Remove-Item -LiteralPath (Join-Path $menuDir $oldName) -Force -ErrorAction SilentlyContinue
    }
    $link = $shell.CreateShortcut((Join-Path $menuDir '233View.lnk'))
    $link.TargetPath = Join-Path $targetFull '233View.exe'
    $link.WorkingDirectory = $targetFull
    $link.IconLocation = (Join-Path $targetFull '233View.exe') + ',0'
    $link.Description = '233VIEW'
    $link.Save()
    $uninstallLink = $shell.CreateShortcut((Join-Path $menuDir 'Uninstall 233View.lnk'))
    $uninstallLink.TargetPath = Join-Path $targetFull 'Uninstall-233View.cmd'
    $uninstallLink.WorkingDirectory = $targetFull
    $uninstallLink.IconLocation = (Join-Path $targetFull '233View.exe') + ',0'
    $uninstallLink.Description = 'Uninstall 233VIEW'
    $uninstallLink.Save()
    $desktopLink = Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::DesktopDirectory)) '233View.lnk'
    $link = $shell.CreateShortcut($desktopLink)
    $link.TargetPath = Join-Path $targetFull '233View.exe'
    $link.WorkingDirectory = $targetFull
    $link.IconLocation = (Join-Path $targetFull '233View.exe') + ',0'
    $link.Description = '233VIEW'
    $link.Save()
} catch { Say ("快捷方式创建警告：" + $_) }

# Per-user Add/Remove Programs entry. Reuse Inno's stable AppId key so an
# upgrade replaces the old entry instead of leaving two products listed.
$uninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{A1B2C3D4-E5F6-4789-9ABC-DEF012345678}_is1'
New-Item -Path $uninstallKey -Force | Out-Null
$totalBytes = (Get-ChildItem -LiteralPath $targetFull -Recurse -File | Measure-Object -Property Length -Sum).Sum
$sizeKb = [int][math]::Max(1, [math]::Ceiling($totalBytes / 1KB))
$uninstallCmd = Join-Path $targetFull 'Uninstall-233View.cmd'
$stringValues = @{
    DisplayName = "233VIEW $version"
    DisplayVersion = $version
    Publisher = '233VIEW'
    InstallLocation = $targetFull
    DisplayIcon = (Join-Path $targetFull '233View.exe') + ',0'
    UninstallString = '"' + $uninstallCmd + '"'
    QuietUninstallString = '"' + $uninstallCmd + '" -Silent'
    InstallDate = (Get-Date -Format 'yyyyMMdd')
}
foreach ($name in $stringValues.Keys) {
    New-ItemProperty -LiteralPath $uninstallKey -Name $name -Value $stringValues[$name] -PropertyType String -Force | Out-Null
}
foreach ($name in @('NoModify', 'NoRepair')) {
    New-ItemProperty -LiteralPath $uninstallKey -Name $name -Value 1 -PropertyType DWord -Force | Out-Null
}
New-ItemProperty -LiteralPath $uninstallKey -Name 'EstimatedSize' -Value $sizeKb -PropertyType DWord -Force | Out-Null

# Only after the replacement uninstall record is live, remove the old Inno
# private uninstaller payload. This keeps the previous entry usable if any
# earlier step throws.
foreach ($name in @('unins000.exe', 'unins000.dat', 'unins000.msg')) {
    Remove-Item -LiteralPath (Join-Path $targetFull $name) -Force -ErrorAction SilentlyContinue
}
Say ("安装完成：233VIEW " + $version + " (build " + $build + ")")
Say '可从开始菜单或 Windows 设置的“应用”中卸载。'
exit 0
