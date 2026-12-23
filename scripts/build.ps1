# SPDX-License-Identifier: GPL-3.0-only
param(
    [ValidateSet('both','client','server')][string]$Side = 'both',
    [string]$OutputRoot = (Join-Path $PSScriptRoot '../../Artifacts/BedrockThrow')
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$versionSource = Get-Content -LiteralPath (Join-Path $repo 'version.lua') -Raw
$versionMatch = [regex]::Match($versionSource, 'BT_VERSION\s*=\s*["'']([^"'']+)["'']')
if (!$versionMatch.Success) { throw 'version.lua does not declare BT_VERSION' }
$expectedVersion = $versionMatch.Groups[1].Value

Push-Location $repo
try {
    # Always package the compiler from this checkout, even for single-side builds.
    & (Join-Path $PSScriptRoot 'build-btpack.ps1')
    $targets = if ($Side -eq 'both') { 'server', 'client' } else { $Side }
    $builtVersion = $null
    foreach ($target in $targets) {
        & xmake f -y -p windows -a x64 -m release "--target_type=$target"
        if ($LASTEXITCODE -ne 0) { throw "Failed to configure $target" }
        & xmake -y BedrockThrow
        if ($LASTEXITCODE -ne 0) { throw "Failed to build $target" }
        $manifest = Join-Path $repo "build/$target/BedrockThrow/manifest.json"
        $dll = Join-Path $repo "build/$target/BedrockThrow/BedrockThrow.dll"
        if (!(Test-Path -LiteralPath $manifest) -or !(Test-Path -LiteralPath $dll)) {
            throw "Missing $target output"
        }
        $meta = Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json
        if ($meta.platform -ne $target -or $meta.name -ne 'BedrockThrow' -or
            $meta.entry -ne 'BedrockThrow.dll' -or $meta.version -ne $expectedVersion) {
            throw "Invalid $target output metadata"
        }
        $builtVersion = $meta.version
    }
    if (!$builtVersion -or $builtVersion -ne $expectedVersion) {
        throw 'Client/server version mismatch'
    }
    & (Join-Path $PSScriptRoot 'package.ps1') -Side $Side -OutputRoot $OutputRoot
} finally {
    Pop-Location
}
