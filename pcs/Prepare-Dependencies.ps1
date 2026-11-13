[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$originalLibs = $env:hMailServerLibs
Push-Location $root
try {
    # Never inherit the global path: it may point into the read-only legacy tree.
    $env:hMailServerLibs = Join-Path $root 'out\libs'
    New-Item -ItemType Directory -Force $env:hMailServerLibs | Out-Null
    $versions = @{}
    & "$root\build\Get-LibraryVersions.ps1" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.+)$') { $versions[$Matches[1]] = $Matches[2] }
    }
    $dependencies = @(
        @{ Name='openssl'; Script='build-openssl.ps1'; Check='out64\lib\libssl.lib' },
        @{ Name='boost'; Script='build-boost.ps1'; Check='stage\lib\libboost_thread-vc142-mt-x64-*.lib' },
        @{ Name='postgresql'; Script='build-pgsql.ps1'; Check='Release\libpq\libpq.lib' },
        @{ Name='mariadb'; Script='build-mariadb.ps1'; Check='build64\libmariadb\RelWithDebInfo\libmariadb.dll' },
        @{ Name='sevenzip'; Script='build-7zip.ps1'; Check='7za.exe' }
    )
    foreach ($dependency in $dependencies) {
        $name = $dependency.Name
        $folder = Join-Path $env:hMailServerLibs $versions["${name}_dir"]
        if (Test-Path (Join-Path $folder $dependency.Check)) { Write-Host "Vorhanden: $name"; continue }
        & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path "$root\libraries" $dependency.Script) -Version $versions[$name]
        if ($LASTEXITCODE) { throw "Build fehlgeschlagen: $name" }
    }
} finally {
    $env:hMailServerLibs = $originalLibs
    Pop-Location
}
