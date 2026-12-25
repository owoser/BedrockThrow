# SPDX-License-Identifier: GPL-3.0-only
param(
    [ValidateSet('both','client','server')][string]$Side = 'both',
    [string]$OutputRoot = (Join-Path $PSScriptRoot '../../Artifacts/BedrockThrow')
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$targets = if ($Side -eq 'both') { @('server', 'client') } else { @($Side) }
$utf8 = [Text.UTF8Encoding]::new($false)

$versionSource = [IO.File]::ReadAllText((Join-Path $repo 'version.lua'))
$versionMatch = [regex]::Match($versionSource, 'BT_VERSION\s*=\s*["'']([^"'']+)["'']')
if (!$versionMatch.Success) { throw 'version.lua does not declare BT_VERSION' }
$expectedVersion = $versionMatch.Groups[1].Value

$bp = Get-Content -LiteralPath (Join-Path $repo 'behavior_pack/manifest.json') -Raw | ConvertFrom-Json
$rp = Get-Content -LiteralPath (Join-Path $repo 'resource_pack/manifest.json') -Raw | ConvertFrom-Json
$bpVersion = ($bp.header.version -join '.')
$rpVersion = ($rp.header.version -join '.')
if ($bpVersion -ne $expectedVersion -or $rpVersion -ne $expectedVersion) {
    throw "Pack manifest version mismatch (expected $expectedVersion)"
}
$resourceDependency = @($bp.dependencies | Where-Object { $_.uuid -eq $rp.header.uuid })
if ($resourceDependency.Count -ne 1 -or ($resourceDependency[0].version -join '.') -ne $rpVersion) {
    throw 'Behavior/resource pack dependency mismatch'
}

$btpackExe = Join-Path $repo 'build/v30/bin/btpack.exe'
$btpackLicense = Join-Path $repo 'build/v30/bin/btpack-LICENSE.txt'
foreach ($required in @($btpackExe, $btpackLicense)) {
    if (!(Test-Path -LiteralPath $required) -or (Get-Item -LiteralPath $required).Length -le 0) {
        throw "Required btpack asset is missing: $required"
    }
}

function Add-ArchiveFile {
    param(
        [System.Collections.Specialized.OrderedDictionary]$Files,
        [string]$ArchivePath,
        [string]$SourcePath
    )
    if ([string]::IsNullOrWhiteSpace($ArchivePath) -or $ArchivePath.Contains('\') -or
        $ArchivePath.StartsWith('/') -or $ArchivePath.Contains(':')) {
        throw "Unsafe archive path: $ArchivePath"
    }
    if ($Files.Contains($ArchivePath)) { throw "Duplicate archive entry: $ArchivePath" }
    if (!(Test-Path -LiteralPath $SourcePath -PathType Leaf)) { throw "Missing source file: $SourcePath" }
    $extension = [IO.Path]::GetExtension($SourcePath).ToLowerInvariant()
    if ($extension -in @('.pdb', '.bbmodel', '.log', '.env', '.pyc')) {
        throw "Forbidden distribution file: $SourcePath"
    }
    $Files[$ArchivePath] = (Resolve-Path -LiteralPath $SourcePath).Path
}

function Add-ArchiveTree {
    param(
        [System.Collections.Specialized.OrderedDictionary]$Files,
        [string]$SourceDirectory,
        [string]$ArchivePrefix
    )
    if (!(Test-Path -LiteralPath $SourceDirectory -PathType Container)) {
        throw "Missing source directory: $SourceDirectory"
    }
    $root = (Resolve-Path -LiteralPath $SourceDirectory).Path
    foreach ($file in Get-ChildItem -LiteralPath $root -File -Recurse) {
        $relative = [IO.Path]::GetRelativePath($root, $file.FullName).Replace('\', '/')
        if ($relative -match '(^|/)(cache|tests|__pycache__)(/|$)') {
            throw "Forbidden distribution path: $relative"
        }
        Add-ArchiveFile $Files ($ArchivePrefix.TrimEnd('/') + '/' + $relative) $file.FullName
    }
}

$versionByTarget = $null
foreach ($target in $targets) {
    $client = $target -eq 'client'
    $modRoot = Join-Path $repo "build/$target/BedrockThrow"
    $metaPath = Join-Path $modRoot 'manifest.json'
    $dllPath = Join-Path $modRoot 'BedrockThrow.dll'
    if (!(Test-Path -LiteralPath $metaPath) -or !(Test-Path -LiteralPath $dllPath)) {
        throw "Missing $target build output"
    }
    $meta = Get-Content -LiteralPath $metaPath -Raw | ConvertFrom-Json
    if ($meta.platform -ne $target -or $meta.name -ne 'BedrockThrow' -or
        $meta.entry -ne 'BedrockThrow.dll' -or $meta.version -ne $expectedVersion) {
        throw "Inconsistent $target build metadata"
    }
    if ($versionByTarget -and $versionByTarget -ne $meta.version) {
        throw 'Client/server version mismatch'
    }
    $versionByTarget = $meta.version

    $directory = Join-Path $OutputRoot $target
    [IO.Directory]::CreateDirectory($directory) | Out-Null
    $extension = if ($client) { 'mcmod' } else { 'zip' }
    $prefix = if ($client) { '' } else { 'BedrockThrow/' }
    $destination = Join-Path $directory "BedrockThrow-$target-v$($meta.version).$extension"
    $temporary = "$destination.$([guid]::NewGuid()).tmp"
    $files = [System.Collections.Specialized.OrderedDictionary]::new()
    $inline = [ordered]@{}

    Add-ArchiveFile $files "${prefix}manifest.json" $metaPath
    Add-ArchiveFile $files "${prefix}BedrockThrow.dll" $dllPath
    Add-ArchiveFile $files "${prefix}btpack.exe" $btpackExe
    Add-ArchiveFile $files "${prefix}btpack-LICENSE.txt" $btpackLicense
    Add-ArchiveFile $files "${prefix}HologramLib-MIT.txt" (Join-Path $repo 'LICENSES/HologramLib-MIT.txt')

    Add-ArchiveTree $files (Join-Path $repo 'packs/default') "${prefix}packs/default"
    Add-ArchiveTree $files (Join-Path $repo 'schemas') "${prefix}schemas"
    foreach ($kind in @('behavior_pack', 'resource_pack')) {
        $source = Join-Path $repo $kind
        Add-ArchiveTree $files $source "${prefix}base/$kind"
        $legacyBase = if ($client) { "${prefix}" } else { "${prefix}world/" }
        $legacyName = if ($kind -eq 'behavior_pack') { 'behavior_packs' } else { 'resource_packs' }
        Add-ArchiveTree $files $source "${legacyBase}${legacyName}/BedrockThrow"
    }

    if (!$client) {
        $examples = @(
            [pscustomobject]@{ Kind = 'behavior'; Manifest = $bp },
            [pscustomobject]@{ Kind = 'resource'; Manifest = $rp }
        )
        foreach ($entry in $examples) {
            $head = $entry.Manifest.header
            $example = ConvertTo-Json -InputObject @([ordered]@{ pack_id = $head.uuid; version = @($head.version) }) -Depth 6
            $inline["${prefix}world/world_$($entry.Kind)_packs.example.json"] = $example + "`n"
        }
    }

    try {
        $zip = [IO.Compression.ZipFile]::Open($temporary, 'Create')
        try {
            foreach ($item in ($files.GetEnumerator() | Sort-Object Key)) {
                [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $item.Value, $item.Key) | Out-Null
            }
            foreach ($item in ($inline.GetEnumerator() | Sort-Object Key)) {
                $archiveEntry = $zip.CreateEntry($item.Key)
                $stream = $archiveEntry.Open()
                try {
                    $bytes = $utf8.GetBytes([string]$item.Value)
                    $stream.Write($bytes, 0, $bytes.Length)
                } finally {
                    $stream.Dispose()
                }
            }
        } finally {
            $zip.Dispose()
        }

        $zip = [IO.Compression.ZipFile]::OpenRead($temporary)
        try {
            $expectedCount = $files.Count + $inline.Count
            if ($zip.Entries.Count -ne $expectedCount) {
                throw "Archive entry count mismatch for $destination"
            }
            $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
            foreach ($entry in $zip.Entries) {
                if (!$seen.Add($entry.FullName)) { throw "Duplicate archive entry $($entry.FullName)" }
            }
            foreach ($item in $files.GetEnumerator()) {
                $archiveEntry = $zip.GetEntry($item.Key)
                if (!$archiveEntry) { throw "Missing archive entry $($item.Key)" }
                $stream = $archiveEntry.Open()
                try {
                    $entryHash = (Get-FileHash -InputStream $stream -Algorithm SHA256).Hash
                } finally {
                    $stream.Dispose()
                }
                $sourceHash = (Get-FileHash -LiteralPath $item.Value -Algorithm SHA256).Hash
                if ($entryHash -ne $sourceHash) { throw "Archive hash mismatch $($item.Key)" }
            }
            foreach ($item in $inline.GetEnumerator()) {
                $archiveEntry = $zip.GetEntry($item.Key)
                if (!$archiveEntry) { throw "Missing generated entry $($item.Key)" }
                $stream = $archiveEntry.Open()
                $reader = [IO.StreamReader]::new($stream, $utf8, $true)
                try {
                    $actual = $reader.ReadToEnd()
                } finally {
                    $reader.Dispose()
                }
                if ($actual -ne [string]$item.Value) { throw "Generated entry mismatch $($item.Key)" }
            }
        } finally {
            $zip.Dispose()
        }

        [IO.File]::Move($temporary, $destination, $true)
        Write-Host "Verified $([IO.Path]::GetFullPath($destination))"
    } finally {
        if (Test-Path -LiteralPath $temporary) {
            Remove-Item -LiteralPath $temporary -Force
        }
    }
}
