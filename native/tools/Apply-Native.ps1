# Applies the built native app to this PC: stops it, copies native/out over the installed copy and starts it again.
$build = Join-Path $PSScriptRoot '..\out\OneTaskBarNative.exe'
$installed = "$env:LOCALAPPDATA\OneTaskBar\App\Native\OneTaskBarNative.exe"
if (-not (Test-Path $build)) { throw 'Build first: native/Build-Native.ps1' }
& $build --stop
Wait-Process -Name OneTaskBarNative -Timeout 10 -ErrorAction SilentlyContinue
Copy-Item $build $installed -Force
cmd /c start '""' "$installed" --replace
Start-Sleep 3
"installed $((Get-FileHash $installed).Hash.Substring(0,16))"
"processes $((Get-Process OneTaskBarNative | Measure-Object).Count) (app and guard)"
