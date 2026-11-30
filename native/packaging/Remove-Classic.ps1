[CmdletBinding()]
param()
# Removes an earlier C# One TaskBar left beside this version: its processes, sign-in and helper tasks, registry entries,
# shortcuts and program files. Settings, backups, the Native folder and the assets (the notification identity reads its
# logos there) stay. The C# uninstaller must not be used for this: it deletes the whole App folder, this version too.
# Exit code 0: removed; 2: the Windows confirmation was declined; anything else: not removed.
$ErrorActionPreference = 'Stop'
$app = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'OneTaskBar\App'
if (-not [string]::Equals([IO.Path]::GetFullPath($PSScriptRoot), [IO.Path]::GetFullPath((Join-Path $app 'Native')), [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Run this from the installed App\Native folder.'
}
$classic = Join-Path $app 'OneTaskBar.exe'
$guard = Join-Path $app 'OneTaskBar.Guard.exe'

function Test-Mentions([string]$text) {
    return [bool]$text -and $text.IndexOf($classic, [StringComparison]::OrdinalIgnoreCase) -ge 0
}

$running = @(Get-Process -Name 'OneTaskBar', 'OneTaskBar.Guard' -ErrorAction SilentlyContinue |
    Where-Object { -not $_.Path -or $_.Path -eq $classic -or $_.Path -eq $guard })
if ($running.Count) {
    if (Test-Path -LiteralPath $classic) { Start-Process -FilePath $classic -ArgumentList '--stop' -WindowStyle Hidden }
    foreach ($process in $running) {
        if (-not $process.WaitForExit(15000)) { throw 'Close the earlier One TaskBar, then retry.' }
    }
}

# The tasks go first: a task with the highest rights must not be left pointing at a file that no longer exists.
function Find-ClassicTasks {
    foreach ($name in 'OneTaskBar.Startup', 'OneTaskBar.AdminHelper') {
        $task = Get-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue
        if ($task -and (Test-Mentions ([string]$task.Actions.Execute))) { $name }
    }
}
foreach ($name in @(Find-ClassicTasks)) {
    try { Unregister-ScheduledTask -TaskName $name -Confirm:$false } catch { }
}
$left = @(Find-ClassicTasks)
if ($left.Count) {
    $names = ($left | ForEach-Object { "'" + $_ + "'" }) -join ','
    $command = '-NoProfile -Command "foreach ($name in @(' + $names + ')) { Unregister-ScheduledTask -TaskName $name -Confirm:$false }"'
    $powershell = Join-Path $env:WINDIR 'System32\WindowsPowerShell\v1.0\powershell.exe'
    try { Start-Process -FilePath $powershell -ArgumentList $command -Verb RunAs -WindowStyle Hidden -Wait }
    catch { Write-Output 'The Windows confirmation was declined; nothing else was removed.'; exit 2 }
    if (@(Find-ClassicTasks).Count) { throw 'A task of the earlier version could not be removed.' }
}

$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$value = [string](Get-ItemProperty -LiteralPath $run -Name 'OneTaskBar' -ErrorAction SilentlyContinue).OneTaskBar
if ((Test-Mentions $value) -or $value.Contains('OneTaskBar.Desktop_t4xw24pnxmkbp!OneTaskBar')) {
    Remove-ItemProperty -LiteralPath $run -Name 'OneTaskBar'
}
$menu = 'HKCU:\Software\Classes\DesktopBackground\Shell\OneTaskBar.Widgets'
$menuCommand = [string](Get-ItemProperty -LiteralPath ($menu + '\command') -ErrorAction SilentlyContinue).'(default)'
if (Test-Mentions $menuCommand) { Remove-Item -LiteralPath $menu -Recurse -Force }
# The C# entry in Windows' app list; this version's own is OneTaskBarNative.
$entry = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\OneTaskBar'
$uninstall = [string](Get-ItemProperty -LiteralPath $entry -ErrorAction SilentlyContinue).UninstallString
if ($uninstall.IndexOf('OneTaskBar\App\Uninstall.ps1', [StringComparison]::OrdinalIgnoreCase) -ge 0) {
    Remove-Item -LiteralPath $entry -Recurse -Force
}

$shell = New-Object -ComObject WScript.Shell
try {
    $links = @()
    $desktop = [Environment]::GetFolderPath('Desktop')
    $programs = [Environment]::GetFolderPath('Programs')
    if ($desktop) { $links += Join-Path $desktop 'One TaskBar.lnk' }
    if ($programs) { $links += Join-Path $programs 'One TaskBar\One TaskBar.lnk' }
    foreach ($path in $links) {
        if ((Test-Path -LiteralPath $path) -and $shell.CreateShortcut($path).TargetPath -eq $classic) { Remove-Item -LiteralPath $path -Force }
    }
    if ($programs) {
        $folder = Join-Path $programs 'One TaskBar'
        if ((Test-Path -LiteralPath $folder) -and -not @(Get-ChildItem -LiteralPath $folder -Force).Count) { Remove-Item -LiteralPath $folder -Force }
    }
} finally { [Runtime.InteropServices.Marshal]::FinalReleaseComObject($shell) | Out-Null }

# Only the files the C# setup wrote, by name.
foreach ($name in 'OneTaskBar.exe', 'OneTaskBar.exe.config', 'OneTaskBar.Guard.exe', 'Read-Apps.ps1', 'Install.ps1', 'Uninstall.ps1',
    'Uninstall.cmd', 'README.md', 'README-ko.md', 'VALIDATION.md', 'docs\NOTIFICATIONS.md', 'LICENSE', 'THIRD_PARTY_NOTICES.txt') {
    $file = Join-Path $app $name
    if (Test-Path -LiteralPath $file -PathType Leaf) { Remove-Item -LiteralPath $file -Force }
}
Get-ChildItem -LiteralPath $app -File -Filter '*.exe.previous-*' | Where-Object { $_.Name -like 'OneTaskBar*' } |
    ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force }
$docs = Join-Path $app 'docs'
if ((Test-Path -LiteralPath $docs) -and -not @(Get-ChildItem -LiteralPath $docs -Force).Count) { Remove-Item -LiteralPath $docs -Force }
Write-Output 'Removed the earlier C# One TaskBar. Settings, pins and widgets were kept.'
