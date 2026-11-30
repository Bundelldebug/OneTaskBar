# Opens the native settings window on a copy of the data folder, shows one page and saves a picture of that window.
# Only messages to our own window are posted. The installed app is started again afterwards.
param([Parameter(Mandatory)][string]$Data, [Parameter(Mandatory)][string]$Out, [int]$Page = 12, [int]$Scroll = 0)
$build = Join-Path $PSScriptRoot '..\out\OneTaskBarNative.exe'
$installed = "$env:LOCALAPPDATA\OneTaskBar\App\Native\OneTaskBarNative.exe"
$folder = (Resolve-Path $Data).Path
$target = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
Add-Type -AssemblyName System.Drawing, System.Windows.Forms
Add-Type 'using System;using System.Runtime.InteropServices;public static class N{[StructLayout(LayoutKind.Sequential)]public struct R{public int L,T,Rt,B;}[DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindow(string c,string t);[DllImport("user32.dll")]public static extern bool GetWindowRect(IntPtr h,out R r);[DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);[DllImport("user32.dll")]public static extern bool SetProcessDPIAware();[DllImport("user32.dll")]public static extern bool SetWindowPos(IntPtr h,IntPtr a,int x,int y,int cx,int cy,uint f);}'
[N]::SetProcessDPIAware() | Out-Null
& $build --stop
Wait-Process -Name OneTaskBarNative -Timeout 8 -ErrorAction SilentlyContinue
$env:ONETASKBAR_DATA_FOLDER = $folder
$p = Start-Process -FilePath $build -ArgumentList '--settings', '--unpackaged' -PassThru
Start-Sleep 5
$h = [N]::FindWindow([NullString]::Value, "One TaskBar 설정")
if ($h -ne [IntPtr]::Zero) {
    [N]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 3) | Out-Null
    # WM_APP + 40: show page $Page scrolled by $Scroll.
    [N]::PostMessage($h, 0x8028, [IntPtr]$Page, [IntPtr]$Scroll) | Out-Null
    Start-Sleep 1
    $r = New-Object N+R
    [N]::GetWindowRect($h, [ref]$r) | Out-Null
    $bmp = New-Object System.Drawing.Bitmap ($r.Rt - $r.L), ($r.B - $r.T)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.L, $r.T, 0, 0, $bmp.Size)
    $bmp.Save($target)
    "window $($bmp.Width)x$($bmp.Height)"
} else {
    'no window'
}
& $build --stop
Wait-Process -Id $p.Id -Timeout 10 -ErrorAction SilentlyContinue
$env:ONETASKBAR_DATA_FOLDER = $null
cmd /c start '""' "$installed" --replace
