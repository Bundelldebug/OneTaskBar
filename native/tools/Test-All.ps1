# Every isolated check on one frozen program, then the sessions that put it in the installed app's place for a while and
# bring the installed app back. Nothing else may show windows or build meanwhile. Checks that judge pixels of the screen
# take turns on it, those in places of their own together; the others run beside them, each on a desktop of its own. -OneByOne runs every check whole, one after
# another on the screen (three times as long): for when a result is in doubt.
#   ./native/tools/Test-All.ps1 -Report .qa-data/<new folder> [-Executable native/out/OneTaskBarNative.exe] [-Modes loc,dex] [-NoSessions]
param([Parameter(Mandatory)][string]$Report, [string]$Executable = 'native/out/OneTaskBarNative.exe', [string[]]$Modes, [switch]$NoSessions, [switch]$OneByOne)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root
if (Test-Path "$Report/matrix") { throw 'Use a new report folder.' }
New-Item -ItemType Directory -Force "$Report/exe", "$Report/matrix" | Out-Null
$exe = "$Report/exe/OneTaskBarNative.exe"
if (-not (Test-Path $exe)) { Copy-Item -LiteralPath $Executable -Destination $exe }
'program ' + (Get-FileHash $exe).Hash
# Without windows of their own; they run beside the others.
$plain = 'loc data apps admin-trust reminder-sync window-table start-key startup-check thread-lifetime update-check rows' -split ' '
# These judge what the screen shows, or need the window in front of it. One that is missing here fails with exit code 86.
$screen = 'bar-widgets buds dex dock-power flight island-reference media-art nowbar-reference reference-motion render-quality topbar-art' -split ' '
# Only half of these does (native/src/core/CheckPart.h).
$split = 'clock-controls dock-row-motion features options widgets' -split ' '
$apart = 'activity activity-output band chips display-parts dock-alignment dock-edges drop fullscreen hud icons island island-order launch linked-apps live-cards live-notifications loading media-logo notice nowbar-order oriel output-devices pinned-tray power-cadence preferences recent-apps reference-ui start-phone topbar-output topbar-power touch widget-displays work-area' -split ' '
$shown = $screen + $split + $apart
# Of those on the screen these use places that do not meet and never take the foreground: each line is a queue of its own.
# The others fill the screen and go one at a time afterwards. Looked at on a screen of this size; on a smaller one the
# places would meet, and all go one at a time.
$places = @(
    @('nowbar-reference'),
    @('clock-controls'),
    @('bar-widgets', 'island-reference'),
    @('topbar-art', 'dock-power')
)
$placesNeed = @{ Width = 2560; Height = 1440 }
if ($Modes) {
    # "pwsh -File" hands a list over as one text. A name that is not known would run nothing and look like a pass.
    $Modes = @($Modes -split ',' | ForEach-Object Trim | Where-Object { $_ })
    $unknown = @($Modes | Where-Object { $_ -notin $plain -and $_ -notin $shown })
    if ($unknown -or -not $Modes) { throw "No such check: $($unknown -join ', ')" }
    $plain = @($plain | Where-Object { $_ -in $Modes }); $shown = @($shown | Where-Object { $_ -in $Modes })
}
Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
public static class CheckDesktop {
 [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)] struct Startup { public int size; public string reserved, desktop, title; public int x, y, width, height, columns, rows, fill, flags; public short show, more; public IntPtr extra, input, output, error; }
 [StructLayout(LayoutKind.Sequential)] struct Started { public IntPtr process, thread; public int processId, threadId; }
 [DllImport("user32.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern IntPtr CreateDesktopW(string name, IntPtr device, IntPtr mode, int flags, uint access, IntPtr security);
 [DllImport("user32.dll")] static extern bool CloseDesktop(IntPtr desktop);
 [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern bool CreateProcessW(string program, string command, IntPtr process, IntPtr thread, bool inherit, uint flags, IntPtr environment, string folder, ref Startup startup, out Started started);
 [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr handle, uint milliseconds);
 [DllImport("kernel32.dll")] static extern bool GetExitCodeProcess(IntPtr process, out int code);
 [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
 // Runs a command to its end, on a new desktop when one is named, and gives its exit code.
 public static int Run(string command, string folder, string name) {
  const uint all = 0x10000000, withoutConsole = 0x08000000, forever = 0xFFFFFFFF;
  bool own = !string.IsNullOrEmpty(name);
  IntPtr desktop = own ? CreateDesktopW(name, IntPtr.Zero, IntPtr.Zero, 0, all, IntPtr.Zero) : IntPtr.Zero;
  if (own && desktop == IntPtr.Zero) throw new Win32Exception();
  try {
   var startup = new Startup { desktop = own ? name : null };
   startup.size = Marshal.SizeOf(typeof(Startup));
   Started started;
   if (!CreateProcessW(null, command, IntPtr.Zero, IntPtr.Zero, false, withoutConsole, IntPtr.Zero, folder, ref startup, out started)) throw new Win32Exception();
   WaitForSingleObject(started.process, forever);
   int code;
   GetExitCodeProcess(started.process, out code);
   CloseHandle(started.process); CloseHandle(started.thread);
   return code;
  } finally { if (own) CloseDesktop(desktop); }
 }
}
'@
function New-Run([string]$Mode, [int]$Look, [string]$Part, [switch]$Apart) {
    $name = "$Mode-$Look" + $(if ($Part) { "-$Part" })
    $probe = "native\tools\Test-NativeProbe.ps1 -Executable `"$exe`" -Mode $Mode -Report `"$Report\matrix\$name`" -UIVersion $Look -Timeout 240" + $(if ($Part) { " -Part $Part" })
    [pscustomobject]@{
        Name = $name; Mode = $Mode; Folder = "$root"; Desktop = $(if ($Apart) { "otb-check-$PID-$name" })
        Command = "cmd.exe /s /c `"powershell.exe -NoProfile -ExecutionPolicy Bypass -File $probe > `"$Report\matrix\$name.log`" 2>&1`""
    }
}
# Each item is a chain of runs that follow one another; the chains run side by side.
$follow = {
    foreach ($run in $_.Runs) {
        $timer = [Diagnostics.Stopwatch]::StartNew()
        $code = try { [CheckDesktop]::Run($run.Command, $run.Folder, $run.Desktop) } catch { "not started: $_" }
        [pscustomobject]@{ Name = $run.Name; Code = $code; Seconds = [math]::Round($timer.Elapsed.TotalSeconds, 1) }
    }
}
$looks = 95, 100
Add-Type -AssemblyName System.Windows.Forms
$size = [Windows.Forms.Screen]::PrimaryScreen.Bounds
if ($OneByOne -or $size.Width -lt $placesNeed.Width -or $size.Height -lt $placesNeed.Height) { $places = @() }
$onScreen = [Collections.Generic.List[object]]::new(); $beside = [Collections.Generic.List[object]]::new(); $lanes = [Collections.Generic.List[object]]::new()
$beside.Add(@{ Runs = @($plain | ForEach-Object { New-Run $_ 95 }) })
foreach ($mode in $shown) {
    foreach ($look in $looks) {
        if ($OneByOne -or $mode -in $screen) { $onScreen.Add((New-Run $mode $look)) }
        elseif ($mode -in $split) {
            $onScreen.Add((New-Run $mode $look 'screen'))
            # The widgets stand on the shell's own desktop, under every other window.
            if ($mode -eq 'widgets') { $beside.Add(@{ Runs = @(New-Run $mode $look 'rest') }) }
            else { $lanes.Add(@{ Runs = @(New-Run $mode $look 'rest' -Apart) }) }
        }
        else { $lanes.Add(@{ Runs = @(New-Run $mode $look -Apart) }) }
    }
}
$expected = $onScreen.Count + ($beside + $lanes | ForEach-Object { $_.Runs.Count } | Measure-Object -Sum).Sum
$module = $env:PSModulePath
# Windows PowerShell must not see the module path of PowerShell 7.
$env:PSModulePath = "$env:WINDIR\System32\WindowsPowerShell\v1.0\Modules"
$watch = [Diagnostics.Stopwatch]::StartNew()
try {
    # A quarter of the processors: the motions judged on the screen must not wait for the others.
    $jobs = @(
        $beside | ForEach-Object -Parallel $follow -ThrottleLimit $beside.Count -AsJob
        if ($lanes.Count) { $lanes | ForEach-Object -Parallel $follow -ThrottleLimit ([math]::Max(1, [Environment]::ProcessorCount / 4)) -AsJob }
    )
    $queues = @(foreach ($place in $places) {
        $runs = @(foreach ($mode in $place) { $onScreen | Where-Object { $_.Mode -eq $mode } })
        if ($runs) { @{ Runs = $runs } }
    })
    $done = @(if ($queues) { $queues | ForEach-Object -Parallel $follow -ThrottleLimit $queues.Count })
    $placed = @($queues | ForEach-Object { $_.Runs.Name })
    $done += @(@{ Runs = @($onScreen | Where-Object { $_.Name -notin $placed }) } | ForEach-Object $follow)
    $done += @($jobs | Wait-Job | Receive-Job)
    $jobs | Remove-Job
} finally { $env:PSModulePath = $module }
"checks took $([math]::Round($watch.Elapsed.TotalSeconds)) s"
$results = @($done | ForEach-Object { "$($_.Name) $($_.Code)" })
$done | ForEach-Object { "$($_.Name) $($_.Seconds)" } | Set-Content "$Report/seconds.txt"
$results | Set-Content "$Report/results.txt"
$failed = @($results | Where-Object { $_ -notmatch ' 0$' })
$failed
"runs $($results.Count), failed $($failed.Count)"
if (-not $results -or $results.Count -ne $expected) { throw "$($results.Count) of $expected runs reported." }
if ($NoSessions) { exit [int]($failed.Count -gt 0) }
$good = $failed.Count -eq 0
foreach ($case in @(@('Recovery', 'Full', 'Owner'), @('Panels', 'Stress', 'Owner'), @('Runtime', 'Used', 'Reference'))) {
    $name = "session-$($case[0])"
    $env:PSModulePath = $null
    & "$env:WINDIR\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File native/tools/Test-NativeSession.ps1 -Mode $case[0] -Scenario $case[1] -Report "$Report/$name" -Executable $exe -UIVersion 95 -DesktopProfile Desktop -WidgetProfile Primary -MediaProfile $case[2] -Seconds 30 *> "$Report/$name.log"
    $env:PSModulePath = $module
    $summary = Get-Content "$Report/$name/summary.json" -Raw | ConvertFrom-Json
    "$name passed $($summary.passed), installed app back $($summary.ownerRestored) $($summary.error)"
    $good = $good -and $summary.passed -and $summary.ownerRestored
}
$runtime = Get-Content "$Report/session-Runtime/runtime.json" -Raw | ConvertFrom-Json
"with music: $($runtime.cyclesOneCorePercent) % of one core by cycles, $($runtime.animationFramesPerSecond) pictures a second, $($runtime.samples[-1].privateBytesMiB) MiB private"
exit [int](-not $good)
