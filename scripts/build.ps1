# SPDX-License-Identifier: GPL-3.0-only
param(
    [ValidateSet('both','client','server')][string]$Side = 'both',
    [string]$OutputRoot = (Join-Path $PSScriptRoot '../../Artifacts/BedrockThrow')
)
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $targets = if ($Side -eq 'both') { 'server', 'client' } else { $Side }
    foreach ($target in $targets) {
        xmake f -y -p windows -a x64 -m release --target_type=$target
        if ($LASTEXITCODE) { throw "Failed to configure $target" }
        xmake -y BedrockThrow
        if ($LASTEXITCODE) { throw "Failed to build $target" }
        $meta = Get-Content -LiteralPath "build/$target/BedrockThrow/manifest.json" -Raw | ConvertFrom-Json
        if ($meta.platform -ne $target -or !(Test-Path "build/$target/BedrockThrow/BedrockThrow.dll")) {
            throw "Invalid $target output"
        }
    }
    if ($Side -eq 'both') {
        $server = Get-Content -LiteralPath build/server/BedrockThrow/manifest.json -Raw | ConvertFrom-Json
        if ($meta.version -ne $server.version) { throw 'Client/server version mismatch' }
    }
    & "$PSScriptRoot/package.ps1" -Side $Side -OutputRoot $OutputRoot
} finally {
    Pop-Location
}
