# Runs --panel-probe from native/out on a copy of the data folder, then starts the installed app again.
# The probe opens panels by itself and sends no input; shots go to %LOCALAPPDATA%\OneTaskBar\Native.
param([Parameter(Mandatory)][string]$Data)
$build = Join-Path $PSScriptRoot '..\out\OneTaskBarNative.exe'
$installed = "$env:LOCALAPPDATA\OneTaskBar\App\Native\OneTaskBarNative.exe"
$folder = (Resolve-Path $Data).Path
& $build --stop
Wait-Process -Name OneTaskBarNative -Timeout 8 -ErrorAction SilentlyContinue
$env:ONETASKBAR_DATA_FOLDER = $folder
$env:ONETASKBAR_PROBE_STYLE = '1'
$probe = Start-Process -FilePath $build -ArgumentList '--panel-probe', '--unpackaged' -PassThru
Wait-Process -Id $probe.Id -Timeout 100 -ErrorAction SilentlyContinue
if (-not $probe.HasExited) {
    Stop-Process -Id $probe.Id -Force
    'probe did not finish in 100 s and was stopped: look for a hang'
} else {
    'probe finished'
}
$env:ONETASKBAR_DATA_FOLDER = $null
$env:ONETASKBAR_PROBE_STYLE = $null
cmd /c start '""' "$installed" --replace
