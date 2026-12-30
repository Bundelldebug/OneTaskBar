# Every isolated check on one frozen program (about 20 minutes), then the sessions that put it in the installed app's
# place for a while and bring the installed app back. Nothing else may show windows or build meanwhile.
#   ./native/tools/Test-All.ps1 -Report .qa-data/<new folder> [-Executable native/out/OneTaskBarNative.exe] [-Modes loc,dex] [-NoSessions]
param([Parameter(Mandatory)][string]$Report, [string]$Executable = 'native/out/OneTaskBarNative.exe', [string[]]$Modes, [switch]$NoSessions)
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
$shown = 'activity activity-output band bar-widgets buds chips clock-controls dex display-parts dock-alignment dock-edges dock-power dock-row-motion drop features flight fullscreen hud icons island island-order island-reference launch linked-apps live-cards live-notifications loading media-art media-logo notice nowbar-order nowbar-reference options oriel output-devices pinned-tray power-cadence preferences recent-apps reference-motion reference-ui render-quality start-phone topbar-art topbar-output topbar-power touch widget-displays widgets work-area' -split ' '
if ($Modes) {
    # "pwsh -File" hands a list over as one text. A name that is not known would run nothing and look like a pass.
    $Modes = @($Modes -split ',' | ForEach-Object Trim | Where-Object { $_ })
    $unknown = @($Modes | Where-Object { $_ -notin $plain -and $_ -notin $shown })
    if ($unknown -or -not $Modes) { throw "No such check: $($unknown -join ', ')" }
    $plain = @($plain | Where-Object { $_ -in $Modes }); $shown = @($shown | Where-Object { $_ -in $Modes })
}
$run = {
    param($root, $exe, $report, $modes, $looks, $timeout)
    Set-Location $root
    # Windows PowerShell must not see the module path of PowerShell 7.
    Remove-Item Env:PSModulePath -ErrorAction SilentlyContinue
    foreach ($mode in $modes) {
        foreach ($look in $looks) {
            & "$env:WINDIR\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File native/tools/Test-NativeProbe.ps1 -Executable $exe -Mode $mode -Report "$report/matrix/$mode-$look" -UIVersion $look -Timeout $timeout *> "$report/matrix/$mode-$look.log"
            "$mode-$look $LASTEXITCODE"
        }
    }
}
$aside = Start-Job -ScriptBlock $run -ArgumentList $root, $exe, $Report, $plain, @(95), 200
$module = $env:PSModulePath
$results = @(& $run $root $exe $Report $shown @(95, 100) 240)
$env:PSModulePath = $module
$results += @($aside | Wait-Job | Receive-Job)
Remove-Job $aside
$results | Set-Content "$Report/results.txt"
$failed = @($results | Where-Object { $_ -notmatch ' 0$' })
$failed
"runs $($results.Count), failed $($failed.Count)"
if (-not $results) { throw 'Nothing ran.' }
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
