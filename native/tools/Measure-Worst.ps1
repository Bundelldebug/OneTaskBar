# The app in the most unfavourable conditions this PC can make, one or more programs in turn. Judge by the worst value.
#   pwsh -File native/tools/Measure-Worst.ps1 -Programs <folder a>,<folder b> -Report .qa-data/<new folder> [-Rounds 3] [-Only motions|session]
# Each folder holds a OneTaskBarNative.exe (the file name has to stay). Conditions: interface 100 with every effect,
# every bar widget and one of every desktop widget, playing music, several live activities, 60 notifications, the first
# opening right after the start, the panels used before the session is measured, and other programs keeping half of the
# processors busy the whole time. What it cannot make is written into the report as not measured.
# The session part puts the program in the installed app's place for about two minutes and brings the installed app back.
param([Parameter(Mandatory)][string[]]$Programs, [Parameter(Mandatory)][string]$Report, [ValidateRange(1, 9)][int]$Rounds = 3,
      [ValidateSet('all', 'motions', 'session')][string]$Only = 'all', [ValidateRange(5, 60)][int]$Seconds = 30)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root
$Programs = @($Programs -split ',' | ForEach-Object Trim | Where-Object { $_ })
if (Test-Path "$Report/worst.json") { throw 'Use a new report folder.' }
New-Item -ItemType Directory -Force $Report | Out-Null
$Report = (Resolve-Path $Report).Path
$list = foreach ($folder in $Programs) {
    $exe = (Resolve-Path (Join-Path $folder 'OneTaskBarNative.exe')).Path
    [pscustomobject]@{ name = Split-Path -Leaf (Split-Path -Parent $exe); exe = $exe; sha256 = (Get-FileHash $exe).Hash }
}
$shell = "$env:WINDIR\System32\WindowsPowerShell\v1.0\powershell.exe"
# Two halves: each has to end well within the time Measure-Motions waits.
$halves = [ordered]@{ launchers = 'cold,start,launchers,player'; panels = 'quick,notices'; rest = 'rest,settings' }
$power = Add-Type -PassThru -Name Power -Namespace Worst -MemberDefinition '[StructLayout(LayoutKind.Sequential)] public struct Status { public byte Ac, Flag, Percent, Reserved; public uint Seconds, Full; } [DllImport("kernel32.dll")] public static extern bool GetSystemPowerStatus(out Status s);'
$status = New-Object 'Worst.Power+Status'
$null = [Worst.Power]::GetSystemPowerStatus([ref]$status)
Add-Type -AssemblyName System.Windows.Forms
$missing = @('a busy graphics card', 'real apps with many windows', 'the time the compositor and the display add')
if ($status.Flag -band 128) { $missing += 'running on battery (no battery here)' } elseif ($status.Ac -ne 0) { $missing += 'running on battery (plugged in)' }
if ([Windows.Forms.Screen]::AllScreens.Count -lt 2) { $missing += 'several monitors (one here)' }
$busy = [Math]::Max(1, [int]([Environment]::ProcessorCount / 2))
$rows = [Collections.Generic.List[object]]::new()
$module = $env:PSModulePath
$load = @()
try {
    # They end by themselves when this script is gone.
    $code = "`$p = Get-Process -Id $PID; while (-not `$p.HasExited) { for (`$i = 0; `$i -lt 300000; `$i++) {} }"
    $load = @(1..$busy | ForEach-Object { Start-Process pwsh -ArgumentList '-NoProfile', '-Command', $code -WindowStyle Hidden -PassThru })
    $env:PSModulePath = $null
    for ($round = 1; $round -le $Rounds; $round++) {
        foreach ($program in $list) {
            if ($Only -ne 'session') {
                foreach ($half in $halves.Keys) {
                    $at = "$Report/$($program.name)-$round-$half"
                    & $shell -NoProfile -ExecutionPolicy Bypass -File native/tools/Measure-Motions.ps1 -Report $at -Exe $program.exe -Parts $halves[$half] -UIVersion 100 -Crowd *> "$at.log"
                    $file = Get-ChildItem $at -Recurse -Filter motion-scenes.json -ErrorAction SilentlyContinue | Select-Object -First 1
                    if (-not $file) { "$($program.name) $round $half gave nothing"; continue }
                    foreach ($scene in (Get-Content $file.FullName -Raw | ConvertFrom-Json).scenes) {
                        $rows.Add([pscustomobject]@{ program = $program.name; round = $round; scene = $scene.scene; refresh = $scene.refreshMs; late = $scene.late; lost = $scene.lostMs
                            longest = $scene.longestMs; answer = $scene.answerMs; megacyclesPerSecond = $scene.megacycles * 1000 / $scene.lastedMs; drawings = $scene.drawings
                            waves = $scene.cardWaves * 1000 / $scene.lastedMs; endlessLate = $scene.endlessLate; endlessLongest = $scene.endlessLongestMs })
                    }
                }
            }
            if ($Only -ne 'motions') {
                $at = "$Report/$($program.name)-$round-session"
                & $shell -NoProfile -ExecutionPolicy Bypass -File native/tools/Test-NativeSession.ps1 -Mode Runtime -Scenario Used -UIVersion 100 -DesktopProfile Desktop -WidgetProfile Primary -MediaProfile Reference -Crowd -Seconds $Seconds -Executable $program.exe -Report $at *> "$at.log"
                $summary = Get-Content "$at/summary.json" -Raw | ConvertFrom-Json
                "$($program.name) $round session passed $($summary.passed), installed app back $($summary.ownerRestored) $($summary.error)"
                if ($summary.runtime) {
                    $rows.Add([pscustomobject]@{ program = $program.name; round = $round; scene = 'session'; cpu = $summary.runtime.cyclesOneCorePercent; frames = $summary.runtime.animationFramesPerSecond
                        private = ($summary.runtime.samples | Measure-Object privateBytesMiB -Maximum).Maximum })
                }
            }
            "$($program.name) $round done"
        }
    }
} finally {
    $env:PSModulePath = $module
    $load | Stop-Process -ErrorAction SilentlyContinue
}
[ordered]@{ programs = @($list); rounds = $Rounds; busyProcessors = $busy; notMeasured = $missing; rows = $rows } | ConvertTo-Json -Depth 5 | Set-Content "$Report/worst.json"
foreach ($program in $list) {
    "== $($program.name) $($program.sha256.Substring(0, 8))"
    foreach ($round in 1..$Rounds) {
        $mine = @($rows | Where-Object { $_.program -eq $program.name -and $_.round -eq $round })
        $moves = @($mine | Where-Object { $_.scene -ne 'session' -and $_.scene -notlike 'rest-*' })
        if ($moves) {
            $worst = $moves | Sort-Object longest -Descending | Select-Object -First 1
            $slow = $moves | Sort-Object answer -Descending | Select-Object -First 1
            "round ${round}: late $(($moves | Measure-Object late -Sum).Sum), lost $([int]($moves | Measure-Object lost -Sum).Sum) ms, longest $([int]$worst.longest) ms ($($worst.scene)), slowest answer $([int]$slow.answer) ms ($($slow.scene)), $([Math]::Round(1000 / $moves[0].refresh)) Hz"
        }
        foreach ($rest in @($mine | Where-Object { $_.scene -like 'rest-*' })) { "  $($rest.scene): $([int]$rest.megacyclesPerSecond) megacycles/s, $($rest.drawings) drawings, card wave $([int]$rest.waves)/s, late $($rest.endlessLate), longest $([int]$rest.endlessLongest) ms" }
        foreach ($session in @($mine | Where-Object scene -eq 'session')) { "  session: $($session.cpu) % of one core by cycles, $($session.frames) frames/s, $($session.private) MiB private at most" }
    }
}
"not measured: $($missing -join '; ')"
