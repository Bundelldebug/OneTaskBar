param(
    [Parameter(Mandatory=$true)][string]$Executable,
    [ValidateRange(5,300)][int]$Seconds=30,
    [string]$DataDirectory,
    [string]$Report,
    [switch]$IsolatedFixture,
    [switch]$Native,
    [string]$Scenario = ''
)
$ErrorActionPreference='Stop'
$Executable=(Resolve-Path -LiteralPath $Executable).Path
if(-not $DataDirectory){$DataDirectory=Join-Path (Split-Path -Parent (Split-Path -Parent $Executable)) 'Data'}
if(-not $Report){$Report=Join-Path (Split-Path -Parent $PSScriptRoot) ('.qa-data\runtime-'+[Guid]::NewGuid().ToString('N')+'.json')}
$taskName = if ($Native) { 'OneTaskBarNative.exe' } else { 'OneTaskBar.exe' }
$taskInfos = @(Get-CimInstance Win32_Process -Filter "Name='$taskName'" | Where-Object {$_.ExecutablePath -eq $Executable})
$taskMainInfo = $taskInfos | Where-Object { -not $Native -or $_.CommandLine -notmatch '(?:^|\s)--guard\s' } | Select-Object -First 1
if(-not $taskMainInfo){throw 'The specified app is not running'}
$taskMain=Get-Process -Id $taskMainInfo.ProcessId
$taskProcesses=@($taskMain)
if ($Native) {
    if ($IsolatedFixture -and $taskMainInfo.CommandLine -notmatch '(?:^|\s)--unpackaged(?:\s|$)') { throw 'Native fixtures must explicitly use unpackaged mode' }
    $taskGuardInfo = $taskInfos | Where-Object { $_.ParentProcessId -eq $taskMainInfo.ProcessId -and $_.CommandLine -match "--guard $($taskMainInfo.ProcessId)(?:\s|$)" } | Select-Object -First 1
    if (-not $taskGuardInfo) { throw 'Native recovery guard is not running' }
    $taskProcesses += Get-Process -Id $taskGuardInfo.ProcessId
    if (-not ('NativeRuntimeReader' -as [type])) {
        Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class NativeRuntimeReader {
 [StructLayout(LayoutKind.Sequential)] public struct PowerStatus { public byte AcLine,BatteryFlag,BatteryPercent,Reserved; public uint BatterySeconds,FullBatterySeconds; }
 [DllImport("kernel32.dll")] public static extern bool GetSystemPowerStatus(out PowerStatus status);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls,string title);
 [DllImport("kernel32.dll")] public static extern IntPtr OpenThread(uint access,bool inherit,uint id);
 [DllImport("kernel32.dll")] public static extern int GetThreadDescription(IntPtr thread,out IntPtr text);
 [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr handle);
 [DllImport("kernel32.dll")] public static extern bool QueryProcessCycleTime(IntPtr process,out ulong cycles);
 [DllImport("kernel32.dll")] public static extern bool QueryThreadCycleTime(IntPtr thread,out ulong cycles);
 [DllImport("kernel32.dll")] public static extern IntPtr LocalFree(IntPtr memory);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd,out uint pid);
 [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeout(IntPtr hwnd,uint message,IntPtr w,IntPtr l,uint flags,uint timeout,out UIntPtr result);
}
'@
    }
} elseif($IsolatedFixture){
    if($taskMainInfo.CommandLine -notmatch '(?:^|\s)--topbar-runtime-probe(?:\s|$)'){
        throw 'Isolated measurements require the idle topbar/dock fixture'
    }
}else{
    $taskGuardInfo=Get-CimInstance Win32_Process -Filter "Name='OneTaskBar.Guard.exe'" | Where-Object {$_.ParentProcessId -eq $taskMainInfo.ProcessId} | Select-Object -First 1
    if(-not $taskGuardInfo){throw 'Recovery helper is not running'}
    $taskProcesses+=Get-Process -Id $taskGuardInfo.ProcessId
}
$taskStarts=@($taskProcesses|ForEach-Object {$_.StartTime})
$taskFilter=($taskProcesses|ForEach-Object {'IDProcess='+$_.Id}) -join ' OR '
function Read-RuntimeState {
    if ($Native) {
        $powerStatus = [NativeRuntimeReader+PowerStatus]::new()
        $powerRead = [NativeRuntimeReader]::GetSystemPowerStatus([ref]$powerStatus)
        $acLine = if ($powerRead -and $powerStatus.AcLine -le 1) { [int]$powerStatus.AcLine } else { $null }
        $batteryPercent = if ($powerRead -and $powerStatus.BatteryPercent -le 100) { [int]$powerStatus.BatteryPercent } else { $null }
        $control = [NativeRuntimeReader]::FindWindow('OneTaskBar.Native.Control',[NullString]::Value)
        [uint32]$controlProcess = 0
        $null = [NativeRuntimeReader]::GetWindowThreadProcessId($control,[ref]$controlProcess)
        if ($controlProcess -ne $taskMain.Id) { throw 'Runtime control belongs to another app' }
        [UIntPtr]$bits = [UIntPtr]::Zero
        $answered = [NativeRuntimeReader]::SendMessageTimeout($control,0x805F,[IntPtr]::Zero,[IntPtr]::Zero,2,2000,[ref]$bits)
        $value = $bits.ToUInt64()
        if ($answered -eq [IntPtr]::Zero -or ($value -band 0x01000000) -eq 0) { return [pscustomobject]@{fixture='native-state-unavailable'} }
        $frameCount = $null
        [UIntPtr]$counter = [UIntPtr]::Zero
        $signature = [NativeRuntimeReader]::SendMessageTimeout($control,0x805F,[IntPtr]2,[IntPtr]::Zero,2,2000,[ref]$counter)
        if ($signature -ne [IntPtr]::Zero -and $counter.ToUInt64() -eq 0x4F544246) {
            $received = [NativeRuntimeReader]::SendMessageTimeout($control,0x805F,[IntPtr]1,[IntPtr]::Zero,2,2000,[ref]$counter)
            if ($received -ne [IntPtr]::Zero) { $frameCount = $counter.ToUInt64() }
        }
        return [pscustomobject]@{acLineStatus=$acLine;batteryPercent=$batteryPercent;frameCount=$frameCount;fixture='native-shell';uiVersion=(($value -shr 8) -band 255);mediaActive=(($value -band 1) -ne 0);mediaPlaying=(($value -band 2) -ne 0);nowBarExpanded=(($value -band 4) -ne 0);islandCreated=(($value -band 8) -ne 0);panelOpen=(($value -band 16) -ne 0);replacing=(($value -band 32) -ne 0)}
    }
    $taskStateFile=Join-Path $DataDirectory 'live-state.json'
    if(-not(Test-Path -LiteralPath $taskStateFile)){return $null}
    $taskState=Get-Content -LiteralPath $taskStateFile -Raw -Encoding UTF8 | ConvertFrom-Json
    [pscustomobject]@{fixture=$taskState.fixture;desktop=$taskState.desktop;mediaActive=$taskState.mediaActive;notifications=$taskState.notificationsAllowed;displays=$taskState.displays;windowCount=$taskState.windowCount;pulseMilliseconds=$taskState.pulseMilliseconds}
}
$null=Get-CimInstance Win32_PerfFormattedData_PerfProc_Process -Filter $taskFilter
$taskBefore=Read-RuntimeState
if($IsolatedFixture -and -not $Native -and $taskBefore.fixture -ne 'idle-topbar-dock'){throw 'The isolated fixture is not ready'}
# Windows adds up processor time in ticks of 15.6 ms. A thread that wakes for less than that is counted as nothing or as
# far too much, so native runs also count the cycles, which Windows keeps by the time stamp counter.
function Read-Cycles {
    $sum = 0.0
    foreach ($process in $taskProcesses) {
        [uint64]$cycles = 0
        if (-not [NativeRuntimeReader]::QueryProcessCycleTime($process.Handle,[ref]$cycles)) { throw 'The cycles of a process cannot be read' }
        $sum += $cycles
    }
    $sum
}
function Read-ThreadCycles([int]$id) {
    $handle = [NativeRuntimeReader]::OpenThread(0x0800,$false,$id)
    if ($handle -eq [IntPtr]::Zero) { return $null }
    try { [uint64]$cycles = 0; if ([NativeRuntimeReader]::QueryThreadCycleTime($handle,[ref]$cycles)) { [double]$cycles } }
    finally { $null = [NativeRuntimeReader]::CloseHandle($handle) }
}
$cyclesPerMs = 1000.0 * (Get-ItemProperty 'HKLM:\HARDWARE\DESCRIPTION\System\CentralProcessor\0').'~MHz'
$threadCyclesBefore = @{}
if ($Native) { foreach ($thread in $taskMain.Threads) { $threadCyclesBefore[$thread.Id] = Read-ThreadCycles $thread.Id }; $taskCycles = Read-Cycles }
$threadBefore = @{}
if ($Native) { foreach ($thread in $taskMain.Threads) { try { $threadBefore[$thread.Id] = $thread.TotalProcessorTime.TotalSeconds } catch {} } }
$taskCpu=($taskProcesses|ForEach-Object {$_.TotalProcessorTime.TotalSeconds}|Measure-Object -Sum).Sum
$taskSamples=[Collections.Generic.List[object]]::new()
$taskTimer=[Diagnostics.Stopwatch]::StartNew()
while($taskTimer.Elapsed.TotalSeconds -lt $Seconds){
    for($taskIndex=0;$taskIndex -lt $taskProcesses.Count;$taskIndex++){
        $taskProcess=$taskProcesses[$taskIndex]
        $taskProcess.Refresh()
        if($taskProcess.HasExited -or $taskProcess.StartTime -ne $taskStarts[$taskIndex]){
            throw 'A measured process changed; restart the sample'
        }
    }
    $taskCounters=@(Get-CimInstance Win32_PerfFormattedData_PerfProc_Process -Filter $taskFilter)
    if($taskCounters.Count -ne $taskProcesses.Count){throw 'Process counters are unavailable'}
    $taskPrivate=($taskCounters|Measure-Object WorkingSetPrivate -Sum).Sum
    $taskWorking=($taskProcesses|Measure-Object WorkingSet64 -Sum).Sum
    $taskBytes=($taskProcesses|Measure-Object PrivateMemorySize64 -Sum).Sum
    $taskSamples.Add([pscustomobject]@{seconds=[Math]::Round($taskTimer.Elapsed.TotalSeconds,2);totalWorkingSetMiB=[Math]::Round($taskWorking/1MB,2);privateWorkingSetMiB=[Math]::Round($taskPrivate/1MB,2);privateBytesMiB=[Math]::Round($taskBytes/1MB,2)})
    $taskRemaining=$Seconds-$taskTimer.Elapsed.TotalSeconds
    if($taskRemaining -gt 0){Start-Sleep -Milliseconds ([int](1000*[Math]::Min(5,$taskRemaining)))}
}
$taskElapsed=$taskTimer.Elapsed.TotalSeconds
if ($Native) { $taskCycles = (Read-Cycles) - $taskCycles }
$taskProcesses|ForEach-Object {$_.Refresh()}
$taskCpuAfter=($taskProcesses|ForEach-Object {$_.TotalProcessorTime.TotalSeconds}|Measure-Object -Sum).Sum
$taskResult=[ordered]@{version=$taskMain.MainModule.FileVersionInfo.ProductVersion;mode=$(if($IsolatedFixture){'isolated-topbar-dock'}else{'installed-app-and-guard'});mainSha256=(Get-FileHash -LiteralPath $Executable).Hash;seconds=[Math]::Round($taskElapsed,2);cpuPercent=[Math]::Round(($taskCpuAfter-$taskCpu)/$taskElapsed/[Environment]::ProcessorCount*100,4);before=$taskBefore;after=(Read-RuntimeState);samples=$taskSamples.ToArray();forcedGc=$false;workingSetTrim=$false}
if ($Native) { $taskResult.mode = if ($IsolatedFixture) { 'native-copy-main-and-guard' } else { 'native-installed-main-and-guard' } }
if ($Native -and $null -ne $taskResult.before.frameCount -and $null -ne $taskResult.after.frameCount -and $taskResult.after.frameCount -ge $taskResult.before.frameCount) {
    $taskResult.animationFramesPerSecond = [Math]::Round(($taskResult.after.frameCount - $taskResult.before.frameCount) / $taskElapsed, 2)
}
$taskResult.scenario = $Scenario
$taskResult.cpuOneCorePercent = [Math]::Round(($taskCpuAfter-$taskCpu)/$taskElapsed*100,4)
if ($Native) { $taskResult.cyclesOneCorePercent = [Math]::Round($taskCycles/$cyclesPerMs/($taskElapsed*1000)*100,4) }
$taskResult.logicalProcessors = [Environment]::ProcessorCount
$taskResult.processes = @($taskProcesses | ForEach-Object { [ordered]@{id=$_.Id;path=$_.Path} })
if ($Native) {
    $modules = @($taskMain.Modules | ForEach-Object { [pscustomobject]@{Name=$_.ModuleName;Start=$_.BaseAddress.ToInt64();End=$_.BaseAddress.ToInt64()+$_.ModuleMemorySize} })
    $threadRows = foreach ($thread in $taskMain.Threads) {
        try {
            $previous = if ($threadBefore.ContainsKey($thread.Id)) { $threadBefore[$thread.Id] } else { 0 }
            $cpuMs = ($thread.TotalProcessorTime.TotalSeconds - $previous) * 1000
            $cycles = Read-ThreadCycles $thread.Id
            $cycleMs = if ($null -ne $cycles) { ($cycles - [double]$threadCyclesBefore[$thread.Id]) / $cyclesPerMs } else { 0 }
            if ($cpuMs -le 0 -and $cycleMs -lt 5) { continue }
            $address = $thread.StartAddress.ToInt64()
            $module = $modules | Where-Object { $address -ge $_.Start -and $address -lt $_.End } | Select-Object -First 1
            $description = ''
            $handle = [NativeRuntimeReader]::OpenThread(0x0800,$false,$thread.Id)
            if ($handle -ne [IntPtr]::Zero) {
                try {
                    $memory = [IntPtr]::Zero
                    if ([NativeRuntimeReader]::GetThreadDescription($handle,[ref]$memory) -ge 0 -and $memory -ne [IntPtr]::Zero) {
                        $description = [Runtime.InteropServices.Marshal]::PtrToStringUni($memory)
                        $null = [NativeRuntimeReader]::LocalFree($memory)
                    }
                } finally { $null = [NativeRuntimeReader]::CloseHandle($handle) }
            }
            [pscustomobject]@{id=$thread.Id;cycleMs=[Math]::Round($cycleMs,1);cpuMs=[Math]::Round($cpuMs,2);module=$module.Name;description=$description}
        } catch {}
    }
    $taskResult.threads = @($threadRows | Sort-Object cycleMs -Descending | Select-Object -First 12)
}
$taskResult.sourceCommit = (& git -C (Split-Path -Parent $PSScriptRoot) rev-parse HEAD)
New-Item -ItemType Directory -Path (Split-Path -Parent ([IO.Path]::GetFullPath($Report))) -Force | Out-Null
$taskResult|ConvertTo-Json -Depth 5|Set-Content -LiteralPath $Report -Encoding utf8
[pscustomobject]@{version=$taskResult.version;cpuPercent=$taskResult.cpuPercent;cpuOneCorePercent=$taskResult.cpuOneCorePercent;cyclesOneCorePercent=$taskResult.cyclesOneCorePercent;averageWorkingSetMiB=[Math]::Round(($taskSamples|Measure-Object totalWorkingSetMiB -Average).Average,2);averagePrivateWorkingSetMiB=[Math]::Round(($taskSamples|Measure-Object privateWorkingSetMiB -Average).Average,2);averagePrivateBytesMiB=[Math]::Round(($taskSamples|Measure-Object privateBytesMiB -Average).Average,2);report=[IO.Path]::GetFullPath($Report)}
