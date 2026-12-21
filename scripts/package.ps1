# SPDX-License-Identifier: GPL-3.0-only
param(
    [ValidateSet('both','client','server')][string]$Side = 'both',
    [string]$OutputRoot = (Join-Path $PSScriptRoot '../../Artifacts/BedrockThrow')
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$targets = if ($Side -eq 'both') { 'server','client' } else { $Side }
$packs = @{}
foreach ($kind in 'behavior','resource') {
    $packs[$kind] = Get-Content -LiteralPath "$repo/${kind}_pack/manifest.json" -Raw | ConvertFrom-Json
}
$dep = $packs.behavior.dependencies[0]
$revision = $packs.resource.header.version -join '.'
if ($dep.uuid -ne $packs.resource.header.uuid -or ($dep.version -join '.') -ne $revision -or
    ($packs.behavior.header.version -join '.') -ne $revision) { throw 'Pack dependency mismatch' }
$version = $null
foreach ($target in $targets) {
    $mod = "$repo/build/$target/BedrockThrow"
    $meta = Get-Content -LiteralPath "$mod/manifest.json" -Raw | ConvertFrom-Json
    if ($meta.platform -ne $target -or $meta.name -ne 'BedrockThrow' -or $meta.entry -ne 'BedrockThrow.dll' -or
        $meta.version -notmatch '^\d+\.\d+\.\d+([-.][0-9A-Za-z.-]+)?$' -or
        ($version -and $version -ne $meta.version)) { throw "Inconsistent build for $target" }
    $version = $meta.version
}
foreach ($target in $targets) {
    $directory = Join-Path $OutputRoot $target
    [IO.Directory]::CreateDirectory($directory) | Out-Null
    $client = $target -eq 'client'
    $ext = if ($client) { 'mcmod' } else { 'zip' }
    $prefix = if ($client) { '' } else { 'BedrockThrow/' }
    $destination = Join-Path $directory "BedrockThrow-$target-v$version.$ext"
    $tmp = "$destination.$([guid]::NewGuid()).tmp"
    $files = [ordered]@{}
    foreach ($name in 'manifest.json','BedrockThrow.dll') {
        $files["$prefix$name"] = "$repo/build/$target/BedrockThrow/$name"
    }
    $packRoot = if ($client) { "" } else { "world/" }
    foreach ($kind in 'behavior','resource') {
        $src = Join-Path $repo "${kind}_pack"
            foreach ($file in Get-ChildItem -LiteralPath $src -File -Recurse) {
                if ($file.Extension -notin '.json','.lang','.png','.ogg') { throw "Unrecognized pack file $file" }
                $relative = [IO.Path]::GetRelativePath($src,$file.FullName).Replace('\','/')
                $files["$packRoot${kind}_packs/BedrockThrow/$relative"] = $file.FullName
            }
    }
    try {
        $zip = [IO.Compression.ZipFile]::Open($tmp,'Create')
        try {
            foreach ($entry in $files.GetEnumerator()) {
                [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,$entry.Value,$entry.Key) | Out-Null
            }
            if (!$client) {
                foreach ($kind in 'behavior','resource') {
                    $head = $packs[$kind].header
                    $json = ConvertTo-Json -InputObject @(@{pack_id=$head.uuid;version=$head.version}) -Depth 5
                    $entry = $zip.CreateEntry("world/world_${kind}_packs.example.json")
                    $writer = [IO.StreamWriter]::new($entry.Open())
                    try { $writer.WriteLine($json) } finally { $writer.Dispose() }
                }
            }
        } finally { $zip.Dispose() }
        $zip = [IO.Compression.ZipFile]::OpenRead($tmp)
        try {
            foreach ($entry in $files.GetEnumerator()) {
                $stream = $zip.GetEntry($entry.Key).Open()
                try { $hash = (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash }
                finally { $stream.Dispose() }
                if ($hash -ne (Get-FileHash -LiteralPath $entry.Value).Hash) { throw "Archive mismatch $($entry.Key)" }
            }
        } finally { $zip.Dispose() }
        [IO.File]::Move($tmp,$destination,$true)
        Write-Host "Verified $([IO.Path]::GetFullPath($destination))"
    } finally {
        if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp }
    }
}
