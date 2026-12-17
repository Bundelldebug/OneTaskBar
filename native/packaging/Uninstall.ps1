[CmdletBinding(SupportsShouldProcess=$true)]
param()
$ErrorActionPreference = 'Stop'
$base = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'OneTaskBar'
$expected = [IO.Path]::GetFullPath((Join-Path $base 'App\Native'))
$target = [IO.Path]::GetFullPath($PSScriptRoot)
if (-not [string]::Equals($target,$expected,[StringComparison]::OrdinalIgnoreCase)) { throw 'Run the uninstaller from the installed App\Native folder.' }
$executable = Join-Path $target 'OneTaskBarNative.exe'
if (-not $PSCmdlet.ShouldProcess($target,'Remove One TaskBar; retain settings, backups and notification identity')) { return }
# Leave the installed directory before deleting it. GUI processes must finish before file removal.
Set-Location -LiteralPath $base
[Environment]::CurrentDirectory = $base
function Invoke-NativeMaintenance([string]$Arguments) {
    $child = Start-Process -FilePath $executable -ArgumentList $Arguments -WorkingDirectory $base -WindowStyle Hidden -PassThru
    if (-not $child.WaitForExit(30000) -or $child.ExitCode -ne 0) {
        throw "One TaskBar maintenance failed ($Arguments)."
    }
}
if (Test-Path -LiteralPath $executable) {
    Invoke-NativeMaintenance '--stop'
    foreach ($process in @(Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $executable })) {
        if (-not $process.WaitForExit(15000)) { throw 'Close One TaskBar, then retry.' }
    }
    Invoke-NativeMaintenance '--restore --unpackaged'
    $admin = Get-ScheduledTask -TaskName 'OneTaskBar.Native.Admin' -ErrorAction SilentlyContinue
    if ($admin -and $admin.Actions.Execute -eq (Join-Path $env:ProgramFiles 'OneTaskBar Helper\OneTaskBarHelper.exe')) {
        $sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
        $registration = Start-Process -FilePath $executable -ArgumentList "--admin-register off $sid" -Verb RunAs -Wait -PassThru
        if ($registration.ExitCode -ne 0) { throw 'Could not unregister administrator support.' }
    }
    $menu = 'HKCU:\Software\Classes\DesktopBackground\Shell\OneTaskBar.Widgets\command'
    if ((Test-Path -LiteralPath $menu) -and ([string](Get-Item -LiteralPath $menu).GetValue('')).StartsWith(('"' + $executable + '"'),[StringComparison]::OrdinalIgnoreCase)) {
        Invoke-NativeMaintenance '--desktop-menu off'
    }
}
$task = Get-ScheduledTask -TaskName 'OneTaskBar.Native' -ErrorAction SilentlyContinue
if ($task -and $task.Actions.Execute -eq $executable) { Unregister-ScheduledTask -InputObject $task -Confirm:$false }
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
# Keep the uninstall entry available for retry if any file remains locked.
# Delete the entry point last so a locked payload can still be retried.
Get-ChildItem -LiteralPath $target -Force | Where-Object { $_.Name -ne 'Uninstall.ps1' } | ForEach-Object {
    Remove-Item -LiteralPath $_.FullName -Recurse -Force
}
Remove-Item -LiteralPath $PSCommandPath -Force
Remove-Item -LiteralPath $target -Force
Remove-Item -LiteralPath 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\OneTaskBarNative' -Recurse -Force
Write-Output 'Removed One TaskBar. Settings, backups, files of the earlier C# version and the notification registration were retained.'
