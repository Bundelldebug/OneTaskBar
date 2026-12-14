# Local synthetic workload. Does not replace the desktop taskbar.
$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath (Split-Path $PSScriptRoot)
try {
    $exe = (Resolve-Path -LiteralPath 'target/release/lunetra.exe').Path
    $owner = Start-Process -FilePath $exe -ArgumentList '--verify','--sample' -WindowStyle Hidden -PassThru
    $marker = 'target/verification/sample-ready'
    $wait = [Diagnostics.Stopwatch]::StartNew()
    do {
        Start-Sleep -Milliseconds 200
        if ($owner.HasExited -or $wait.Elapsed.TotalSeconds -gt 65) { throw 'Fixture did not reach idle' }
    } until ((Test-Path -LiteralPath $marker) -and (Get-Content -LiteralPath $marker -Raw) -eq $owner.Id)
    Start-Sleep -Seconds 2
    $children = Get-CimInstance -ClassName Win32_Process -Filter "Name='msedgewebview2.exe'" -Property ProcessId,ParentProcessId
    $ids = @($owner.Id)
    do {
        $new = @($children | Where-Object { $_.ParentProcessId -in $ids -and $_.ProcessId -notin $ids } | Select-Object -ExpandProperty ProcessId)
        $ids += $new
    } while ($new.Count)
    $before = Get-Process -Id $ids -ErrorAction SilentlyContinue | Select-Object Id,CPU
    $timer = [Diagnostics.Stopwatch]::StartNew()
    Start-Sleep -Seconds 8
    $after = Get-Process -Id $ids -ErrorAction SilentlyContinue | Select-Object Id,CPU,WorkingSet64,PrivateMemorySize64
    $seconds = $timer.Elapsed.TotalSeconds
    $cpu = 0
    foreach ($p in $after) {
        $prior = $before | Where-Object Id -eq $p.Id
        if ($prior) { $cpu += ($p.CPU - $prior.CPU) }
    }
    $report = [ordered]@{
        Sha256 = (Get-FileHash -LiteralPath $exe).Hash
        Seconds = [math]::Round($seconds,2)
        Processes = @($after).Count
        CpuSeconds = [math]::Round($cpu,4)
        OneCorePercent = [math]::Round(100*$cpu/$seconds,2)
        PrivateMiB = [math]::Round(($after | Measure-Object PrivateMemorySize64 -Sum).Sum/1MB,1)
        SummedWorkingSetMiB = [math]::Round(($after | Measure-Object WorkingSet64 -Sum).Sum/1MB,1)
    }
    if (!$owner.WaitForExit(30000) -or $owner.ExitCode -ne 0) { throw 'Isolated check failed' }
    $report | ConvertTo-Json | Set-Content -LiteralPath 'target/verification/idle.json'
    $report | ConvertTo-Json
} finally {
    Pop-Location
}
