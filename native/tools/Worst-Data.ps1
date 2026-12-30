# Dot-sourced by the measuring tools. Changes a copy of the data to the most the app can show at once. What is on is
# listed here only; the kinds of desktop widgets and their grid come from the app's own source.
$WorstSettings = [ordered]@{
    # effects
    Animations = $true; Blur = $true; Hover = $true; LightEffects = $false; Limit60Hz = $false; FluidGlow = 10
    FluidIconGlow = $true; LiquidGlass = $true; LiquidRefraction = $true; WidgetGlass = $true; LaunchBloom = $true
    # what the dock and its neighbours show
    ShowNowBar = $true; NowBarSideCapsule = $true; NowBarLargeCover = $true; DynamicIsland = $true; SquircleIsland = $true
    ShowLowerBarWidgets = $true; BarWidgets = 'system,world,focus,media,storage,uptime,ai-usage,reminders'
    RunningDots = $true; Seconds = $true; DockSearchButton = $true; DockDesktopsButton = $true; NotificationBadge = $true
    ActiveWindowEdge = $true; DockInputLanguage = $true; StartMenuMedia = $true; DesktopWidgets = $true
    # samples of live activities: a download, a call, an assistant that answers (its chip's light runs all the time), an update
    NowBarDummy = 4
}

function Set-WorstData([string]$Data, [string]$Repo) {
    $path = Join-Path $Data 'settings.json'
    $settings = Get-Content -LiteralPath $path -Raw -Encoding UTF8 | ConvertFrom-Json
    foreach ($key in $WorstSettings.Keys) { $settings | Add-Member -NotePropertyName $key -NotePropertyValue $WorstSettings[$key] -Force }
    $settings | Add-Member -NotePropertyName NativeWidgetDisplays -NotePropertyValue @() -Force
    [IO.File]::WriteAllText($path, ($settings | ConvertTo-Json -Depth 50), [Text.UTF8Encoding]::new($false))
    # One of every kind of widget in its first size, laid out from the top left as long as there is room.
    $grid = [regex]::Match((Get-Content -LiteralPath (Join-Path $Repo 'native/src/desktop/WidgetTiles.h') -Raw), 'kCell = (\d+), kGap = (\d+)')
    $cell = [int]$grid.Groups[1].Value; $gap = [int]$grid.Groups[2].Value
    $source = Get-Content -LiteralPath (Join-Path $Repo 'native/src/desktop/WidgetCatalog.cpp') -Raw -Encoding UTF8
    $kinds = [regex]::Matches($source, '\{L"([a-z-]+)", L"[^"]*", \d+, \{L"(\d)x(\d)"')
    if (-not $grid.Success -or $kinds.Count -lt 2) { throw 'The widget catalogue could not be read from the source' }
    Add-Type -AssemblyName System.Windows.Forms
    $screen = [Windows.Forms.Screen]::PrimaryScreen.WorkingArea
    $x = $gap; $y = $gap; $high = 0
    $slots = foreach ($kind in $kinds) {
        $across = [int]$kind.Groups[2].Value; $down = [int]$kind.Groups[3].Value
        $width = $across * $cell + ($across - 1) * $gap; $height = $down * $cell + ($down - 1) * $gap
        if ($x + $width -gt $screen.Width) { $x = $gap; $y += $high + $gap; $high = 0 }
        if ($y + $height -gt $screen.Height) { break }
        [ordered]@{ Height = $height; Id = [Guid]::NewGuid().ToString('N'); Key = "$($kind.Groups[1].Value):${across}x$down"; Monitor = ''; Width = $width; X = $x; Y = $y }
        $x += $width + $gap; $high = [Math]::Max($high, $height)
    }
    [IO.File]::WriteAllText((Join-Path $Data 'desktop-widgets.json'), (ConvertTo-Json -InputObject @($slots) -Depth 5), [Text.UTF8Encoding]::new($false))
    "widgets $(@($slots).Count) of $($kinds.Count) kinds"
}
