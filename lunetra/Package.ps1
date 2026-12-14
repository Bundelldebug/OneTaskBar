[CmdletBinding(DefaultParameterSetName='Local')]
param(
    [Parameter(ParameterSetName='Store',Mandatory)][string]$IdentityName,
    [Parameter(ParameterSetName='Store',Mandatory)][string]$Publisher,
    [Parameter(ParameterSetName='Store',Mandatory)][string]$PublisherDisplayName
)
$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    $sdk = Get-ChildItem -Path "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\makeappx.exe" |
        Sort-Object { [version]$_.Directory.Parent.Name } -Descending | Select-Object -First 1
    if (-not $sdk) { throw 'Windows SDK MakeAppx.exe is required.' }
    if ((rustc -Vv) -notcontains 'host: x86_64-pc-windows-msvc') { throw 'Use x64 MSVC Rust.' }
    cargo build --locked --release
    if ($LASTEXITCODE) { throw 'Cargo build failed.' }
    $meta = cargo metadata --locked --offline --format-version 1 --filter-platform x86_64-pc-windows-msvc | ConvertFrom-Json
    if ($LASTEXITCODE) { throw 'Cargo metadata failed.' }

    $stage = Join-Path $PWD ("target/stage-" + [guid]::NewGuid())
    $assets = New-Item -ItemType Directory -Path "$stage/Assets" -Force
    $notices = New-Item -ItemType Directory -Path "$stage/Notices"
    New-Item -ItemType Directory -Path 'out' -Force | Out-Null
    Copy-Item -LiteralPath 'target/release/lunetra.exe' -Destination "$stage/Lunetra.exe"
    Copy-Item -Path 'assets/Logo*.png' -Destination $assets.FullName
    Copy-Item -Path 'assets/*-LICENSE.txt' -Destination $notices.FullName

    $text = [Text.StringBuilder]::new()
    foreach ($pkg in ($meta.packages | Sort-Object name,version)) {
        if ($pkg.name -eq 'lunetra') { continue }
        [void]$text.AppendLine("=== $($pkg.name) $($pkg.version) | $($pkg.license) ===")
        if ($pkg.name -like 'webview2-com*') {
            [void]$text.AppendLine('See webview2-rs-LICENSE.txt.')
            continue
        }
        $licenses = Get-ChildItem -LiteralPath (Split-Path $pkg.manifest_path) -File |
            Where-Object { $_.Name -match '^(LICENSE|COPYING|NOTICE|UNLICENSE)' }
        if (!$licenses) { throw "Missing notice for $($pkg.name)" }
        foreach ($file in $licenses) {
            [void]$text.AppendLine([IO.File]::ReadAllText($file.FullName))
        }
    }
    [IO.File]::WriteAllText("$stage/Notices/Rust.txt", $text.ToString())

    [xml]$manifest = Get-Content -LiteralPath 'store/AppxManifest.xml' -Raw -Encoding UTF8
    $version = ($meta.packages | Where-Object name -eq 'lunetra').version
    $manifest.Package.Identity.Version = "$version.0"
    if ($PSCmdlet.ParameterSetName -eq 'Store') {
        $manifest.Package.Identity.Name = $IdentityName
        $manifest.Package.Identity.Publisher = $Publisher
        $manifest.Package.Properties.PublisherDisplayName = $PublisherDisplayName
    }
    $manifest.Save("$stage/AppxManifest.xml")
    $base = Join-Path $PWD "out/Lunetra-$version-x64-$($PSCmdlet.ParameterSetName)"
    & $sdk.FullName pack /d $stage /p "$base.msix" /o
    if ($LASTEXITCODE) { throw 'MakeAppx failed.' }
    if ($PSCmdlet.ParameterSetName -eq 'Local') {
        # The desktop shell may still have the previous preview mapped.
        $portable = New-Item -ItemType Directory -Path $base -Force
        Copy-Item -LiteralPath "$stage/Lunetra.exe","$stage/Notices" -Destination $portable.FullName -Recurse -Force
        Compress-Archive -LiteralPath "$stage/Lunetra.exe","$stage/Notices" -DestinationPath "$base.zip" -Force
        try {
            Copy-Item -LiteralPath "$stage/Lunetra.exe" -Destination 'out/Lunetra.exe' -Force
            Copy-Item -LiteralPath "$stage/Notices" -Destination 'out' -Recurse -Force
        } catch [System.IO.IOException] {
            Write-Warning "Could not refresh the shared preview. Use $base/Lunetra.exe. $($_.Exception.Message)"
        }
    }
    Get-FileHash -LiteralPath "$stage/Lunetra.exe","$base.msix"
} finally {
    Pop-Location
}
