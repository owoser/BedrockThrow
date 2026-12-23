# SPDX-License-Identifier: GPL-3.0-only
param(
    [string]$Python = 'python'
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$build = Join-Path $repo 'build/v30/btpack-build'
$bin = Join-Path $repo 'build/v30/bin'
$launcher = Join-Path $build 'btpack_launcher.py'
$exe = Join-Path $bin 'btpack.exe'
$licenseOutput = Join-Path $bin 'btpack-LICENSE.txt'

function Invoke-Python {
    param([string[]]$Arguments)
    & $Python @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Python command failed ($LASTEXITCODE): $Python $($Arguments -join ' ')"
    }
}

Push-Location $repo
try {
    [IO.Directory]::CreateDirectory($build) | Out-Null
    [IO.Directory]::CreateDirectory($bin) | Out-Null
    if (Test-Path -LiteralPath $exe) {
        Remove-Item -LiteralPath $exe -Force
    }
    if (Test-Path -LiteralPath $licenseOutput) {
        Remove-Item -LiteralPath $licenseOutput -Force
    }

    $launcherText = "from tools.btpack.cli import main`n`nif __name__ == '__main__':`n    raise SystemExit(main())`n"
    [IO.File]::WriteAllText($launcher, $launcherText, [Text.UTF8Encoding]::new($false))

    $null = Invoke-Python @('-m', 'PyInstaller', '--version')
    $work = Join-Path $build 'work'
    $schemas = Join-Path $repo 'schemas'
    $rules = Join-Path $repo 'src-common/config/Rules.h'
    $versionFile = Join-Path $repo 'version.lua'
    $behaviorPack = Join-Path $repo 'behavior_pack'
    $resourcePack = Join-Path $repo 'resource_pack'
    $defaultPack = Join-Path $repo 'packs/default'
    Invoke-Python @(
        '-m', 'PyInstaller',
        '--noconfirm', '--clean', '--onefile', '--console',
        '--name', 'btpack',
        '--paths', $repo,
        '--distpath', $bin,
        '--workpath', $work,
        '--specpath', $build,
        '--hidden-import', 'tools.btpack.compiler',
        '--hidden-import', 'tools.btpack.fields',
        '--hidden-import', 'tools.btpack.resources',
        '--add-data', "$behaviorPack;behavior_pack",
        '--add-data', "$resourcePack;resource_pack",
        '--add-data', "$defaultPack;packs/default",
        '--add-data', "$versionFile;.",
        '--add-data', "$schemas;schemas",
        '--add-data', "$rules;src-common/config",
        $launcher
    )

    if (!(Test-Path -LiteralPath $exe) -or (Get-Item -LiteralPath $exe).Length -le 0) {
        throw 'PyInstaller did not create build/v30/bin/btpack.exe'
    }

    $pythonLicenseResult = Invoke-Python @('-c', 'import pathlib,sys; print(pathlib.Path(sys.base_prefix) / "LICENSE.txt")')
    $pythonLicense = ($pythonLicenseResult | Select-Object -Last 1).Trim()
    if (!(Test-Path -LiteralPath $pythonLicense)) {
        throw "Python LICENSE.txt not found: $pythonLicense"
    }
    $copyingResult = Invoke-Python @(
        '-c',
        'import pathlib,PyInstaller; r=pathlib.Path(PyInstaller.__file__).resolve().parent.parent; hits=list(r.glob("pyinstaller-*.dist-info/licenses/COPYING.txt")); print(hits[0] if hits else "")'
    )
    $copying = ($copyingResult | Select-Object -Last 1).Trim()
    if (!$copying -or !(Test-Path -LiteralPath $copying)) {
        throw 'PyInstaller COPYING.txt not found in installed distribution metadata'
    }

    $pythonText = [IO.File]::ReadAllText($pythonLicense)
    $pyInstallerText = [IO.File]::ReadAllText($copying)
    $combined = @(
        'BedrockThrow btpack third-party notices',
        '=======================================',
        '',
        'Python runtime license',
        '----------------------',
        $pythonText.TrimEnd(),
        '',
        'PyInstaller license',
        '-------------------',
        $pyInstallerText.TrimEnd(),
        ''
    ) -join "`n"
    [IO.File]::WriteAllText($licenseOutput, $combined, [Text.UTF8Encoding]::new($false))
    if ((Get-Item -LiteralPath $licenseOutput).Length -le 0) {
        throw 'Failed to assemble build/v30/bin/btpack-LICENSE.txt'
    }
    Write-Host "Built $exe"
    Write-Host "Wrote $licenseOutput"
} finally {
    Pop-Location
}
