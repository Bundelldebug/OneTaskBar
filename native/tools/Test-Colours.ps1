# Finds a colour written where it is used instead of in native/src/gfx/Colours.h, and a value that stands there twice.
#   pwsh -File native/tools/Test-Colours.ps1
# Left out: the checks and probes, the tables of their own that Colours.h names, and generated files.
$ErrorActionPreference = 'Stop'
$source = Join-Path (Split-Path -Parent $PSScriptRoot) 'src'
$apart = 'Checks|Capture|Probe|WaveBench|MotionFilm|LocTables|[\\/]Colours\.h$|WidgetCatalog\.cpp$|[\\/]Activities\.cpp$|SettingsIcons\.cpp$|Recovery\.cpp$'
$byte = '(?:0x[0-9A-Fa-f]{2}|\d{1,3})'
$part = "(?:$byte ?/ ?255\.f|\d?\.\d+f|[01](?:\.f)?)"
$written = "ColorF\($part, ?$part, ?$part(?=[,)])", '(?:ColorF|Rgb|Hex)\(0x[0-9A-Fa-f]{6,8}\b', "\bArgb\([^,;]+, ?$byte, ?$byte, ?$byte\)", 'ColorF\(0(?=, ?[\d.])', '(?<![\w{])0x[0-9A-Fa-f]{6}\b(?![0-9A-Fa-f]|,? ?0x[0-9A-F]{4}\b)' -join '|'
$found = foreach ($file in Get-ChildItem $source -Recurse -Include *.cpp, *.h | Where-Object FullName -NotMatch $apart) {
    Select-String -LiteralPath $file.FullName -Pattern $written -CaseSensitive | Where-Object { $_.Line -notmatch '^\s*//|&=? 0x[0-9A-F]{6}\b|0x[0-9A-F]{2}000000 \| colour::' } |
        ForEach-Object { "$($file.FullName.Substring($source.Length + 1)):$($_.LineNumber): $($_.Line.Trim())" }
}
$twice = Select-String -LiteralPath (Join-Path $source 'gfx/Colours.h') -Pattern '= (0x[0-9A-F]{6});' | Group-Object { $_.Matches[0].Groups[1].Value } | Where-Object Count -gt 1 | ForEach-Object { "Colours.h has $($_.Name) $($_.Count) times" }
$found; $twice
if ($found -or $twice) { exit 1 }
'Every colour stands in gfx/Colours.h once.'
