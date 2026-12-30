param([Parameter(Mandatory)][string]$Report,[string]$Exe='native/out/OneTaskBarNative.exe',[string]$Parts='start,launchers,player',[int]$UIVersion=95,[switch]$Crowd)
# Frame timing of the app's transitions on a copy of the data. Shows its own windows; replaces nothing and stops nothing.
$ErrorActionPreference='Stop'
$repo=(Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$target=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
if(-not $target.StartsWith($repo+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Reports must stay in this checkout'}
if(Test-Path (Join-Path $target 'data')){throw 'Use a fresh report directory'}
$data=Join-Path $target 'data'; New-Item -ItemType Directory -Force $data|Out-Null
Get-ChildItem (Join-Path ([Environment]::GetFolderPath('UserProfile')) 'AppData\Local\OneTaskBar\Data') -Filter *.json -File|Copy-Item -Destination $data
$path=Join-Path $data 'settings.json'
$settings=Get-Content $path -Raw -Encoding UTF8|ConvertFrom-Json
foreach($pair in @(@('UIVersion',$UIVersion),@('WeatherAutoLocation',$false),@('WeatherPlace',$null),@('EmergencyExit',$false),@('StartMenuMedia',$true))){$settings|Add-Member -NotePropertyName $pair[0] -NotePropertyValue $pair[1] -Force}
[IO.File]::WriteAllText($path,($settings|ConvertTo-Json -Depth 50),[Text.UTF8Encoding]::new($false))
if($Crowd){. (Join-Path $PSScriptRoot 'Worst-Data.ps1'); Set-WorstData $data $repo; $Parts+=',crowd'}
$names='ONETASKBAR_DATA_FOLDER','ONETASKBAR_REPORT_FOLDER','ONETASKBAR_PROBE_MOTIONS'
$old=@{}; foreach($n in $names){$old[$n]=[Environment]::GetEnvironmentVariable($n)}
try{
  $env:ONETASKBAR_DATA_FOLDER=$data;$env:ONETASKBAR_REPORT_FOLDER=$target;$env:ONETASKBAR_PROBE_MOTIONS=$Parts
  $p=Start-Process -FilePath (Resolve-Path $Exe).Path -ArgumentList '--panel-probe','--unpackaged' -PassThru
  if(-not $p.WaitForExit(75000)){Stop-Process -Id $p.Id -Force;'timed out'}
}finally{foreach($n in $names){[Environment]::SetEnvironmentVariable($n,$old[$n])}}
$f=Get-ChildItem $target -Recurse -Filter motion-scenes.json|Select-Object -First 1
$s=Get-Content $f.FullName -Raw -Encoding UTF8|ConvertFrom-Json
$s.scenes|Select-Object scene,moving,late,@{n='lostMs';e={[int]$_.lostMs}},@{n='longest';e={[math]::Round($_.longestMs,1)}},@{n='workMean';e={[math]::Round($_.workMeanMs,2)}},@{n='workMax';e={[math]::Round($_.workMaxMs,1)}},@{n='call';e={[int]$_.callMs}},@{n='slow (at/interval/work)';e={($_.slow|Select-Object -First 6|ForEach-Object{$_ -join '/'}) -join ' '}}|Format-Table -AutoSize
"refresh $([math]::Round($s.scenes[0].refreshMs,2)) ms, passed $($s.passed), late $(($s.scenes|Measure-Object late -Sum).Sum) of $(($s.scenes|Measure-Object moving -Sum).Sum), lost $([int]($s.scenes|Measure-Object lostMs -Sum).Sum) ms"
"motion without an end (a playing wave): late $(($s.scenes|Measure-Object endlessLate -Sum).Sum) of $(($s.scenes|Measure-Object endlessMoving -Sum).Sum), lost $([int]($s.scenes|Measure-Object endlessLostMs -Sum).Sum) ms"
($s.checks|Where-Object{-not $_.passed}).name
