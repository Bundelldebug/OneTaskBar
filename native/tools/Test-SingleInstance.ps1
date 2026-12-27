# Starts the installed app many times at once and checks that one app and one guard are left; then closes it and starts it
# again while it is still closing. Ends with the installed app running, as before.
[CmdletBinding()]
param([ValidateRange(2, 20)][int]$Starts = 8)
$ErrorActionPreference = 'Stop'
$exe = Join-Path $env:LOCALAPPDATA 'OneTaskBar\App\Native\OneTaskBarNative.exe'
function Get-Copies {
    @(Get-CimInstance Win32_Process -Filter "Name='OneTaskBarNative.exe'" | Where-Object { $_.ExecutablePath -eq $exe })
}
function Start-Copy { cmd /c start '""' "`"$exe`"" --replace }
function Wait-Settled([int]$Seconds) {
    # Settled: the same two processes for three looks.
    $last = ''; $same = 0
    for ($i = 0; $i -lt $Seconds * 2; $i++) {
        Start-Sleep -Milliseconds 500
        $now = (Get-Copies | Sort-Object ProcessId | ForEach-Object ProcessId) -join ','
        if ($now -and $now -eq $last) { $same++ } else { $same = 0 }
        $last = $now
        if ($same -ge 3 -and @($now -split ',').Count -eq 2) { break }
    }
    $copies = Get-Copies
    $guards = @($copies | Where-Object { $_.CommandLine -match '--guard ' })
    $apps = @($copies | Where-Object { $_.CommandLine -notmatch '--guard ' })
    [pscustomobject]@{ Apps = $apps.Count; Guards = $guards.Count; App = $apps.ProcessId -join ','; Passed = $apps.Count -eq 1 -and $guards.Count -eq 1 }
}
$results = [ordered]@{}
1..$Starts | ForEach-Object { Start-Copy }
$results.WhileRunning = Wait-Settled 15
& $exe --stop
1..$Starts | ForEach-Object { Start-Copy }
$results.WhileClosing = Wait-Settled 25
& $exe --stop
for ($i = 0; $i -lt 40 -and (Get-Copies).Count; $i++) { Start-Sleep -Milliseconds 250 }
$results.ClosedAfterMs = $i * 250
1..$Starts | ForEach-Object { Start-Copy }
$results.FromNothing = Wait-Settled 20
$results.Passed = $results.WhileRunning.Passed -and $results.WhileClosing.Passed -and $results.FromNothing.Passed
[pscustomobject]$results | ConvertTo-Json -Depth 4
if (-not $results.Passed) { exit 1 }
