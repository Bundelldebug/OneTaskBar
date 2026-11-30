[CmdletBinding(SupportsShouldProcess=$true)]
param()
$ErrorActionPreference = 'Stop'
$base = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'OneTaskBar'
$expected = [IO.Path]::GetFullPath((Join-Path $base 'App\Native'))
$target = [IO.Path]::GetFullPath($PSScriptRoot)
if (-not [string]::Equals($target,$expected,[StringComparison]::OrdinalIgnoreCase)) { throw 'Run the uninstaller from the installed App\Native folder.' }
$executable = Join-Path $target 'OneTaskBarNative.exe'
if (-not $PSCmdlet.ShouldProcess($target,'Remove One TaskBar; retain settings, backups and notification identity')) { return }
$preferences = Join-Path $base 'Data\settings.json'
if (Test-Path -LiteralPath $preferences) {
    $settings = Get-Content -LiteralPath $preferences -Raw | ConvertFrom-Json
    if ($settings.DesktopMenuEntry -or $settings.AdminWindowSupport) { throw 'First turn off desktop-menu entry and administrator-window support in One TaskBar settings, then retry.' }
}
if (Test-Path -LiteralPath $executable) {
    $processes = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $executable })
    & $executable --stop
    foreach ($process in $processes) {
        if (-not $process.WaitForExit(15000)) { throw 'Close One TaskBar, then retry.' }
    }
    & $executable --restore --unpackaged
}
$task = Get-ScheduledTask -TaskName 'OneTaskBar.Native' -ErrorAction SilentlyContinue
if ($task -and $task.Actions.Execute -eq $executable) { Unregister-ScheduledTask -TaskName 'OneTaskBar.Native' -Confirm:$false }
$shell = New-Object -ComObject WScript.Shell
try {
    foreach ($folder in @([Environment]::GetFolderPath('Desktop'),[Environment]::GetFolderPath('Programs'))) {
        if (-not $folder) { continue }
        foreach ($name in 'One TaskBar.lnk', 'One TaskBar Native.lnk') {
            $link = Join-Path $folder $name
            if ((Test-Path -LiteralPath $link) -and $shell.CreateShortcut($link).TargetPath -eq $executable) { Remove-Item -LiteralPath $link -Force }
        }
    }
} finally { [Runtime.InteropServices.Marshal]::FinalReleaseComObject($shell) | Out-Null }
Remove-Item -LiteralPath 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\OneTaskBarNative' -Recurse -Force -ErrorAction SilentlyContinue
# Exact fixed directory checked above; never delete the shared App, Data or Packages directories.
Remove-Item -LiteralPath $target -Recurse -Force
Write-Output 'Removed One TaskBar. Settings, backups, files of the earlier C# version and the notification registration were retained.'
