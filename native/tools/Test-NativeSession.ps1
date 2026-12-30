[CmdletBinding()]
param(
    [ValidateSet('Panels','Recovery','Runtime')][Parameter(Mandatory)][string]$Mode,
    [Parameter(Mandatory)][string]$Report,
    [string]$Executable = 'native/out/OneTaskBarNative.exe',
    [ValidateSet(85,90,95,100)][int]$UIVersion = 100,
    [ValidateSet('Owner','Desktop','Dex')][string]$DesktopProfile = 'Owner',
    [ValidateSet('Owner','Primary')][string]$WidgetProfile = 'Owner',
    [ValidateSet('Owner','Hidden','Reference')][string]$MediaProfile = 'Owner',
    [ValidateSet('Screenshots','SceneLedger')][string]$CaptureProfile = 'Screenshots',
    [ValidateSet('Full','Stress','Folders','Fresh','Used')][string]$Scenario = 'Full',
    [ValidateRange(5,60)][int]$Seconds = 30,
    # Everything the app can show at once (Worst-Data.ps1), with live activities and many notifications.
    [switch]$Crowd,
    # An assistant that answers the whole time: sample activities, of which the third is the assistant.
    [switch]$Answering
)
$ErrorActionPreference = 'Stop'
if (($Mode -eq 'Runtime') -ne ($Scenario -in @('Fresh','Used'))) { throw 'Runtime requires Fresh or Used; other checks require Full, Stress or Folders' }
if ($CaptureProfile -eq 'SceneLedger' -and ($Mode -ne 'Runtime' -or $Scenario -ne 'Used')) { throw 'SceneLedger is a performance-only Used workload; it does not verify pixels' }
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$build = (Resolve-Path -LiteralPath $Executable).Path
$installed = Join-Path ([Environment]::GetFolderPath('UserProfile')) 'AppData\Local\OneTaskBar\App\Native\OneTaskBarNative.exe'
$target = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
if (-not $target.StartsWith($repo + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Reports must stay inside this checkout' }
if (Test-Path (Join-Path $target 'summary.json')) { throw 'Use a fresh report directory' }
$ownerHash = (Get-FileHash -LiteralPath $installed).Hash
$owner = @(Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $installed })
if ($owner.Count -ne 2) { throw 'Expected the installed app and guard before starting' }
if (Get-Process -Name OneTaskBar -ErrorAction SilentlyContinue) { throw 'The C# app is running' }
$data = Join-Path $target 'data'
New-Item -ItemType Directory -Force $data | Out-Null
$source = Join-Path ([Environment]::GetFolderPath('UserProfile')) 'AppData\Local\OneTaskBar\Data'
Get-ChildItem -LiteralPath $source -Filter '*.json' -File | Copy-Item -Destination $data -Force
$settingsPath = Join-Path $data 'settings.json'
# Windows PowerShell 5.1 has no ConvertFrom-Json -AsHashtable: the same dictionaries come from the .NET serializer.
function Read-JsonHash([string]$path) {
    Add-Type -AssemblyName System.Web.Extensions
    $serializer = New-Object System.Web.Script.Serialization.JavaScriptSerializer
    $serializer.MaxJsonLength = [int]::MaxValue
    $serializer.DeserializeObject([IO.File]::ReadAllText($path, [Text.Encoding]::UTF8))
}$settings = Read-JsonHash $settingsPath
$settings.UIVersion = $UIVersion
if ($MediaProfile -eq 'Hidden') {
    if ($Mode -ne 'Runtime' -or $Scenario -ne 'Fresh') { throw 'Hidden media is a quiet fresh runtime workload only' }
    $settings.ShowNowBar = $false
    $settings.DynamicIsland = $false
    $settings.NowBarDummy = 0
    $settings.NowBarDummyMedia = $false
}
if ($MediaProfile -eq 'Reference') {
    if ($Mode -ne 'Runtime' -or $Scenario -ne 'Used' -or $DesktopProfile -ne 'Desktop') { throw 'Reference media is a copied modern-NowBar Used Desktop workload only' }
    $settings.ShowNowBar = $true
    $settings.NowBarStyle = 1
    $settings.NowBarRound = 0
    $settings.NowBarMediaWidth = 164
}
if ($DesktopProfile -ne 'Owner') {
    $settings.DexDesktop = $DesktopProfile -eq 'Dex'
    $settings.TopStatusBar = $DesktopProfile -eq 'Dex'
}
# A disconnected monitor's widgets correctly stay hidden in the owner profile.
# Remap only the isolated copy when an explicit primary-display workload is requested.
if ($WidgetProfile -eq 'Primary') {
    $widgetPath = Join-Path $data 'desktop-widgets.json'
    $slots = @(Read-JsonHash $widgetPath)
    if ($slots.Count -eq 0) { throw 'The primary widget workload needs existing copied widgets' }
    foreach ($slot in $slots) { $slot.Monitor = '' }
    ConvertTo-Json -InputObject $slots -Depth 50 | Set-Content -LiteralPath $widgetPath -Encoding utf8
    $settings.DesktopWidgets = $true
    $settings.NativeWidgetDisplays = @()
}
if ($Answering) { $settings.NowBarDummy = 3 }
$settings.WeatherAutoLocation = $false
$settings.WeatherPlace = $null
$settings.EmergencyExit = $false
$settings | ConvertTo-Json -Depth 50 | Set-Content -LiteralPath $settingsPath -Encoding utf8
if ($Crowd) {
    . (Join-Path $PSScriptRoot 'Worst-Data.ps1')
    $null = Set-WorstData $data $repo
}
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class NativeSessionState {
 [StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left,Top,Right,Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct AppBar { public uint Size; public IntPtr Window; public uint Callback,Edge; public Rect Bounds; public IntPtr Parameter; }
 [DllImport("shell32.dll")] public static extern UIntPtr SHAppBarMessage(uint message,ref AppBar data);
 [DllImport("user32.dll")] public static extern bool SystemParametersInfo(uint action,uint count,out Rect rect,uint flags);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls,string title);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr parent,IntPtr after,string cls,string title);
 [DllImport("user32.dll")] public static extern IntPtr GetWindowLongPtr(IntPtr hwnd,int index);
 [DllImport("user32.dll")] public static extern bool GetLayeredWindowAttributes(IntPtr hwnd,out uint color,out byte alpha,out uint flags);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd,out uint pid);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hwnd,uint message,IntPtr w,IntPtr l);
}
'@
if ($Mode -eq 'Runtime' -and -not ('NativeSessionVisual' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public class NativeSurfaceState { public string Title; public int Left,Top,Width,Height; }
public static class NativeSessionVisual {
 delegate bool EnumProc(IntPtr hwnd,IntPtr state);
 [StructLayout(LayoutKind.Sequential)] struct Rect { public int Left,Top,Right,Bottom; }
 [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc callback,IntPtr state);
 [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
 [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd,out uint pid);
 [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr hwnd,out Rect rect);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr hwnd,StringBuilder text,int size);
 public static NativeSurfaceState[] Snapshot(uint process) {
  var rows=new List<NativeSurfaceState>();
  EnumWindows((window,state)=>{
   uint pid; GetWindowThreadProcessId(window,out pid);
   if(pid!=process || !IsWindowVisible(window)) return true;
   Rect rect; if(!GetWindowRect(window,out rect)) return true;
   var text=new StringBuilder(128); GetWindowText(window,text,128);
   rows.Add(new NativeSurfaceState {Title=text.ToString(),Left=rect.Left,Top=rect.Top,Width=rect.Right-rect.Left,Height=rect.Bottom-rect.Top});
   return true;
  },IntPtr.Zero);
  return rows.ToArray();
 }
}
'@
}
function Read-DesktopState {
    $rect = [NativeSessionState+Rect]::new()
    if (-not [NativeSessionState]::SystemParametersInfo(48,0,[ref]$rect,0)) { throw 'Could not read work area' }
    $tray = [NativeSessionState]::FindWindow('Shell_TrayWnd',[NullString]::Value)
    [uint32]$color = 0; [byte]$alpha = 0; [uint32]$flags = 0
    $layered = [NativeSessionState]::GetLayeredWindowAttributes($tray,[ref]$color,[ref]$alpha,[ref]$flags)
    $bar = [NativeSessionState+AppBar]::new()
    $bar.Size = [Runtime.InteropServices.Marshal]::SizeOf($bar)
    $bar.Window = $tray
    $barState = [NativeSessionState]::SHAppBarMessage(4,[ref]$bar).ToUInt64()
    [ordered]@{ workArea = @($rect.Left,$rect.Top,$rect.Right,$rect.Bottom); taskbarStyle = [NativeSessionState]::GetWindowLongPtr($tray,-20).ToInt64(); appbarState = $barState; layered = $layered; alpha = [int]$alpha; flags = $flags; color = $color }
}
function Owned-DesktopSignature($state) {
    # Takeover owns the mask and appbar state. Explorer/other apps may independently change the topmost bit.
    [ordered]@{ workArea=$state.workArea; maskStyle=([long]$state.taskbarStyle -band 0x80020); appbarState=$state.appbarState; layered=$state.layered; alpha=$state.alpha; flags=$state.flags; color=$state.color } | ConvertTo-Json -Compress
}
function Close-Fixture($process) {
    if (-not $process -or $process.HasExited) { return }
    $control = [NativeSessionState]::FindWindow('OneTaskBar.Native.Control',[NullString]::Value)
    [uint32]$windowProcess = 0
    $null = [NativeSessionState]::GetWindowThreadProcessId($control,[ref]$windowProcess)
    if ($windowProcess -eq $process.Id) { $null = [NativeSessionState]::PostMessage($control,16,[IntPtr]::Zero,[IntPtr]::Zero) }
    if (-not $process.WaitForExit(8000)) { Stop-Process -Id $process.Id -Force; $process.WaitForExit() }
}
function Wait-InstalledControl {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    do {
        $installedIds = @(Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $installed } | Select-Object -ExpandProperty Id)
        $window = [IntPtr]::Zero
        do {
            $window = [NativeSessionState]::FindWindowEx([IntPtr]::Zero,$window,'OneTaskBar.Native.Control',[NullString]::Value)
            if ($window -ne [IntPtr]::Zero) {
                [uint32]$windowProcess = 0
                $null = [NativeSessionState]::GetWindowThreadProcessId($window,[ref]$windowProcess)
                if ($installedIds -contains $windowProcess) { return $true }
            }
        } while ($window -ne [IntPtr]::Zero)
        Start-Sleep -Milliseconds 100
    } while ($watch.ElapsedMilliseconds -lt 10000)
    return $false
}
$names = @('ONETASKBAR_DATA_FOLDER','ONETASKBAR_REPORT_FOLDER','ONETASKBAR_PROBE_STYLE','ONETASKBAR_PROBE_STRESS','ONETASKBAR_GUARD_PROBE','ONETASKBAR_PROBE_MEASURE','ONETASKBAR_PROBE_NO_CAPTURE','ONETASKBAR_PROBE_CROWD')
$oldEnvironment = @{}
foreach ($name in $names) { $oldEnvironment[$name] = [Environment]::GetEnvironmentVariable($name) }
$result = [ordered]@{ mode = $Mode; scenario = $Scenario; sourceCommit = (& git -C $repo rev-parse HEAD); executable = $build; sha256 = (Get-FileHash $build).Hash; uiVersion = $UIVersion; desktopProfile = $DesktopProfile; widgetProfile = $WidgetProfile; mediaProfile = $MediaProfile; captureProfile = $CaptureProfile; crowd = [bool]$Crowd; visualVerification = ($CaptureProfile -eq 'Screenshots' -and ($Mode -eq 'Panels' -or $Scenario -eq 'Used')); passed = $false; ownerRestored = $false }
# The panel workload takes 47 pictures including the search sum and timer (the top status bar adds five) and one of every widget kind placed.
$panelCount = if ($settings.TopStatusBar) { 52 } else { 47 }
function Test-Shots($names) { @($names | Where-Object { $_ -like 'native-panel-*' }).Count -eq $panelCount -and @($names | Where-Object { $_ -like 'native-widget-*' }).Count -ge 1 }
function Test-StressShots($names) {
    $expected = @(foreach ($panel in @('start','apps','search')) {
        foreach ($phase in @('hover','quick-turn','late-turn')) {
            "native-stress-$panel-$phase.png"
        }
    })
    if ($settings.TopStatusBar) {
        $expected += @('native-panel-top.png','native-panel-top-media.png','native-panel-top-quick.png','native-panel-top-calendar.png','native-panel-top-notices.png')
    }
    if ($names.Count -ne $expected.Count) {
        return $false
    }
    foreach ($name in $expected) {
        if ($names -cnotcontains $name) {
            return $false
        }
    }
    return $true
}
$probe = $null
try {
    $result.ownerControlReadyBefore = Wait-InstalledControl
    if (-not $result.ownerControlReadyBefore) { throw 'Installed control window did not become ready' }
    for ($stopAttempt = 0; $stopAttempt -lt 2; $stopAttempt++) {
        $stopping = @(Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $installed })
        & $installed --stop
        foreach ($process in $stopping) { $null = $process.WaitForExit(10000) }
        if (-not (Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $installed })) { break }
        Start-Sleep -Milliseconds 250
    }
    if (Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $installed }) { throw 'Installed app did not stop' }
    $result.before = Read-DesktopState
    $env:ONETASKBAR_DATA_FOLDER = $data
    $env:ONETASKBAR_REPORT_FOLDER = $target
    $env:ONETASKBAR_PROBE_STYLE = if ($Scenario -ne 'Folders') { '1' } else { $null }
    $env:ONETASKBAR_PROBE_STRESS = if ($Scenario -eq 'Stress') { '1' } else { $null }
    $env:ONETASKBAR_GUARD_PROBE = if ($Mode -eq 'Recovery') { '1' } else { $null }
    $env:ONETASKBAR_PROBE_MEASURE = if ($Mode -eq 'Runtime' -and $Scenario -eq 'Used') { '1' } else { $null }
    $env:ONETASKBAR_PROBE_NO_CAPTURE = if ($CaptureProfile -eq 'SceneLedger') { '1' } else { $null }
    $env:ONETASKBAR_PROBE_CROWD = if ($Crowd) { '1' } else { $null }
    $arguments = if ($Mode -eq 'Recovery' -or ($Mode -eq 'Runtime' -and $Scenario -eq 'Fresh')) { @('--replace','--unpackaged') } elseif ($Mode -eq 'Runtime') { @('--replace','--panel-probe','--unpackaged') } else { @('--panel-probe','--unpackaged') }
    $probe = Start-Process -FilePath $build -ArgumentList $arguments -WindowStyle Hidden -PassThru
    if ($Mode -eq 'Runtime') {
        if ($Scenario -eq 'Used') {
            $ready = $false
            for ($attempt = 0; $attempt -lt 180; $attempt++) {
                if ($probe.HasExited) { throw 'Runtime fixture exited before measurement' }
                $logPath = Join-Path $target 'native.log'
                if ((Test-Path -LiteralPath $logPath) -and (Get-Content -LiteralPath $logPath -Raw).Contains('runtime-ready:')) { $ready = $true; break }
                Start-Sleep -Seconds 1
            }
            if (-not $ready) { throw 'Panel workload did not finish in 180 seconds' }
        }
        Start-Sleep -Seconds 10
        $runtimePath = Join-Path $target 'runtime.json'
        & (Join-Path $repo 'tools/Measure-Runtime.ps1') -Native -IsolatedFixture -Executable $build -Seconds $Seconds -Scenario $Scenario -Report $runtimePath
        $runtime = Get-Content -LiteralPath $runtimePath -Raw | ConvertFrom-Json
        $result.visibleTopLevelWindows = @([NativeSessionVisual]::Snapshot([uint32]$probe.Id))
        $result.passed = $runtime.before.fixture -eq 'native-shell' -and $runtime.before.replacing -and -not $runtime.before.panelOpen -and -not $runtime.before.nowBarExpanded -and -not $runtime.after.panelOpen
        if ($Scenario -eq 'Used') {
            $result.screenshots = @(Get-ChildItem -LiteralPath $target -Filter '*.png' | Select-Object -ExpandProperty Name)
            $workloadLog = Get-Content -LiteralPath (Join-Path $target 'native.log') -Raw
            $result.scenes = @([regex]::Matches($workloadLog, '\[probe-scene\] (native-(?:panel|widget)-[^\r\n]+\.png)') | ForEach-Object { $_.Groups[1].Value })
            $coverage = if ($CaptureProfile -eq 'SceneLedger') { (Test-Shots $result.scenes) -and $result.screenshots.Count -eq 0 } else { Test-Shots $result.screenshots }
            $result.workloadPassed = $coverage -and
                $workloadLog.Contains('shots start drawer search query quick media wifi sound bluetooth power') -and
                $workloadLog -notmatch '\[data\] write failed|\[app\] failed:|settle timeout'
            $result.passed = $result.passed -and $result.workloadPassed
        }
        $result.runtime = $runtime
        $result.scope = if ($Scenario -eq 'Used') { 'Main and guard after the complete panel workload, sample media, real production message loop, ten seconds settled; administrator helper excluded' } else { 'Fresh main and guard, real media session state, ten seconds settled; administrator helper excluded' }
        if ($CaptureProfile -eq 'SceneLedger') { $result.scope += '; capture disabled with complete scene ledger: performance only, no visual verification' }
        if ($MediaProfile -eq 'Reference') {
            $result.scope += '; copied reference NowBar style with playing sample, retaining the owner style in live data'
            $result.continuousAnimationReached = $runtime.before.mediaPlaying -and $runtime.after.mediaPlaying -and $runtime.animationFramesPerSecond -ge 30
            $result.passed = $result.passed -and $result.continuousAnimationReached
        }
    } elseif ($Mode -eq 'Panels') {
        if (-not $probe.WaitForExit(180000)) { throw 'Panel probe exceeded 180 seconds' }
        $result.exitCode = $probe.ExitCode
        $result.screenshots = @(Get-ChildItem -LiteralPath $target -Filter '*.png' | Select-Object -ExpandProperty Name)
        $log = Get-Content (Join-Path $target 'native.log') -Raw
        $complete = if ($Scenario -eq 'Stress') {
            (Test-StressShots $result.screenshots) -and $log.Contains('stress done') -and
                (-not $settings.TopStatusBar -or $log.Contains('top bar done'))
        } elseif ($Scenario -eq 'Folders') {
            $log -match 'widget edits 1{7}\b'
        } else {
            (Test-Shots $result.screenshots) -and $log.Contains('shots start drawer search query quick media wifi sound bluetooth power')
        }
        $result.passed = $probe.ExitCode -eq 0 -and $complete -and $log -notmatch '\[data\] write failed|\[app\] failed:|settle timeout'
    } else {
        $fixtureWindow = [IntPtr]::Zero
        for ($attempt = 0; $attempt -lt 60; $attempt++) {
            $fixtureWindow = [NativeSessionState]::FindWindowEx([IntPtr](-3),[IntPtr]::Zero,'OneTaskBar.Native.GuardFixture',[NullString]::Value)
            if ($fixtureWindow -ne [IntPtr]::Zero) { break }
            if ($probe.HasExited) { throw 'Recovery fixture exited before its guard was ready' }
            Start-Sleep -Milliseconds 100
        }
        if ($fixtureWindow -eq [IntPtr]::Zero) { throw 'No isolated guard control window' }
        [uint32]$guardProcessId = 0
        $null = [NativeSessionState]::GetWindowThreadProcessId($fixtureWindow,[ref]$guardProcessId)
        $guard = Get-Process -Id $guardProcessId
        if ($guard.Path -ne $build) { throw 'Guard path mismatch' }
        $guardInfo = Get-CimInstance Win32_Process -Filter "ProcessId=$guardProcessId"
        if ($guardInfo.ParentProcessId -ne $probe.Id -or $guardInfo.CommandLine -notmatch "--guard $($probe.Id)(?:\s|$)") { throw 'Guard does not belong to the fixture' }
        Start-Sleep -Seconds 2
        $result.during = Read-DesktopState
        $result.takeoverActive = $result.during.layered -and $result.during.alpha -eq 0 -and ($result.during.taskbarStyle -band 32) -ne 0
        $null = [NativeSessionState]::PostMessage($fixtureWindow,0x8001,[IntPtr]::Zero,[IntPtr]::Zero)
        Start-Sleep -Milliseconds 350
        $result.disabledIgnored = -not $probe.HasExited
        $settings.EmergencyExit = $true
        $settings | ConvertTo-Json -Depth 50 | Set-Content -LiteralPath $settingsPath -Encoding utf8
        $null = [NativeSessionState]::PostMessage($fixtureWindow,0x8001,[IntPtr]::Zero,[IntPtr]::Zero)
        $result.mainEnded = $probe.WaitForExit(6000)
        $result.guardEnded = $guard.WaitForExit(6000)
        $expected = Owned-DesktopSignature $result.before
        $watch = [Diagnostics.Stopwatch]::StartNew()
        do {
            $result.after = Read-DesktopState
            $result.exactOwnedDesktopRestore = $expected -eq (Owned-DesktopSignature $result.after)
            $result.exactDesktopRestore = ($result.before | ConvertTo-Json -Compress) -eq ($result.after | ConvertTo-Json -Compress)
            $result.unownedExStyleChange = ([long]$result.before.taskbarStyle -bxor [long]$result.after.taskbarStyle) -band (-bnot 0x80020L)
            if (-not $result.exactOwnedDesktopRestore) { Start-Sleep -Milliseconds 100 }
        } while (-not $result.exactOwnedDesktopRestore -and $watch.ElapsedMilliseconds -lt 5000)
        $result.restoreWaitMs = [int]$watch.ElapsedMilliseconds
        $result.passed = $result.takeoverActive -and $result.disabledIgnored -and $result.mainEnded -and $result.guardEnded -and $result.exactOwnedDesktopRestore
        $result.scope = 'Own guard window triggers emergency queue; work area, appbar state and owned mask bits restored exactly; full styles and unrelated changes retained; physical shortcut not pressed'
    }
} catch {
    $result.error = $_.Exception.Message
} finally {
    Close-Fixture $probe
    if ($Mode -in @('Recovery','Runtime') -and $probe) {
        $guards = @(Get-CimInstance Win32_Process -Filter "Name='OneTaskBarNative.exe'" | Where-Object { $_.ExecutablePath -eq $build -and $_.CommandLine -match "--guard $($probe.Id)(?:\s|$)" })
        foreach ($entry in $guards) { Wait-Process -Id $entry.ProcessId -Timeout 6 -ErrorAction SilentlyContinue }
        & $build --restore --unpackaged
    }
    foreach ($name in $names) { [Environment]::SetEnvironmentVariable($name,$oldEnvironment[$name]) }
    if (-not (Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $installed })) {
        cmd /c start '""' "`"$installed`"" --replace
    }
    Start-Sleep -Seconds 3
    $running = @(Get-Process -Name OneTaskBarNative -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $installed })
    $result.ownerControlReadyAfter = Wait-InstalledControl
    $result.ownerRestored = $running.Count -eq 2 -and (Get-FileHash -LiteralPath $installed).Hash -eq $ownerHash -and $result.ownerControlReadyAfter
    $result.ownerProcesses = @($running.Id)
    $result.ownerSha256 = $ownerHash
    $result | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $target 'summary.json') -Encoding utf8
    $result | ConvertTo-Json -Depth 6
}
if (-not $result.passed -or -not $result.ownerRestored) { throw 'Native session check failed; see summary.json' }
