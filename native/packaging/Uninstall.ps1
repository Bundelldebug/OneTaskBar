[CmdletBinding(SupportsShouldProcess=$true)]
param([switch]$Quiet)
$ErrorActionPreference = 'Stop'
# Started from Windows' app list this window closes at once, so the outcome is told in a message (issue 39).
$words = if ((Get-UICulture).TwoLetterISOLanguageName -eq 'ko') {
    @{ done = 'One TaskBar를 제거했습니다. 설정과 백업은 남겨 두었습니다.'; failed = 'One TaskBar를 제거하지 못했습니다. 다시 시도해 주세요.' }
} else {
    @{ done = 'One TaskBar was removed. Your settings and backups were kept.'; failed = 'One TaskBar could not be removed. Please try again.' }
}
function Show-Outcome([string]$text, [string]$icon) {
    if ($Quiet) { return }
    Add-Type -AssemblyName System.Windows.Forms
    [void][Windows.Forms.MessageBox]::Show($text, 'One TaskBar', 'OK', $icon)
}
trap {
    Show-Outcome ($words.failed + "`n`n" + $_.Exception.Message) 'Error'
    Write-Output ('Not removed: ' + $_.Exception.Message)
    exit 1
}
$base = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'OneTaskBar'
$expected = [IO.Path]::GetFullPath((Join-Path $base 'App\Native'))
$target = [IO.Path]::GetFullPath($PSScriptRoot)
if (-not [string]::Equals($target,$expected,[StringComparison]::OrdinalIgnoreCase)) { throw 'Run the uninstaller from the installed App\Native folder.' }
$executable = Join-Path $target 'OneTaskBarNative.exe'
if (-not $PSCmdlet.ShouldProcess($target,'Remove One TaskBar; retain settings and backups')) { return }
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
# Windows can hold a program's file for a moment after it has ended.
foreach ($left in 9..0) {
    try {
        Get-ChildItem -LiteralPath $target -Force | Where-Object { $_.Name -ne 'Uninstall.ps1' } | Remove-Item -Recurse -Force
        break
    } catch {
        if (-not $left) { throw }
        Start-Sleep -Milliseconds 500
    }
}
Remove-Item -LiteralPath $PSCommandPath -Force
Remove-Item -LiteralPath $target -Force
Remove-Item -LiteralPath 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\OneTaskBarNative' -Recurse -Force
# The registration for Windows notifications would stay in the app list as a second One TaskBar. An earlier C# version still
# installed beside this one uses it too. It holds no settings, and failing to remove it does not undo the removal.
if (-not (Test-Path -LiteralPath (Join-Path $base 'App\OneTaskBar.exe'))) {
    try { Get-AppxPackage -Name 'OneTaskBar.Desktop' | Remove-AppxPackage } catch { Write-Output ('Notification registration: ' + $_.Exception.Message) }
}
Write-Output 'Removed One TaskBar. Settings and backups were kept.'
Show-Outcome $words.done 'Information'
