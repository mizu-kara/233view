# register-icon-index-task.ps1 -- keep package-logos.sha256 fresh.
#
# Registers one per-user Scheduled Task with an at-logon trigger and a daily
# trigger. The task re-runs index-package-logos.ps1 in the installed directory.
# Unregister removes only our task. Keep this file ASCII-only (PowerShell 5.1).
param(
    [Parameter(Mandatory = $true)][string]$Directory,
    [switch]$Unregister,
    [string]$TaskName = '233View Package Logo Index'
)

$ErrorActionPreference = 'Stop'

if ($Unregister) {
    try {
        $task = Get-ScheduledTask -TaskName $TaskName -ErrorAction SilentlyContinue
        if ($task) {
            Unregister-ScheduledTask -TaskName $TaskName -Confirm:$false -ErrorAction Stop
            Write-Output ("removed task: " + $TaskName)
        }
    } catch { Write-Warning ("Could not remove scheduled task: " + $_) }
    exit 0
}

$dir = [IO.Path]::GetFullPath($Directory).TrimEnd('\')
$script = Join-Path $dir 'index-package-logos.ps1'
if (-not (Test-Path -LiteralPath $script -PathType Leaf)) {
    throw "index script not found: $script"
}

$user = [System.Security.Principal.WindowsIdentity]::GetCurrent().Name
$powershell = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
$arguments = '-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File "' +
             $script + '" -Directory "' + $dir + '"'
try {
    $action = New-ScheduledTaskAction -Execute $powershell -Argument $arguments
    $logon = New-ScheduledTaskTrigger -AtLogOn -User $user
    $daily = New-ScheduledTaskTrigger -Daily -At (Get-Date).Date.AddHours(3).AddMinutes(30)
    $principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
    $settings = New-ScheduledTaskSettingsSet -StartWhenAvailable -AllowStartIfOnBatteries `
        -DontStopIfGoingOnBatteries -MultipleInstances IgnoreNew `
        -ExecutionTimeLimit (New-TimeSpan -Minutes 10)

    Register-ScheduledTask -TaskName $TaskName -Action $action -Trigger @($logon, $daily) `
        -Principal $principal -Settings $settings -Force `
        -Description 'Refresh the 233View AppX logo hash index.' | Out-Null
    Write-Output ("registered task: " + $TaskName)
} catch {
    Write-Warning ("Scheduled task registration unavailable; viewer startup refresh remains active: " + $_)
}
exit 0
