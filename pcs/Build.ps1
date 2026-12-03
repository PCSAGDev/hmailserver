[CmdletBinding()]
param(
    [ValidateSet('Release','Debug')][string]$Configuration = 'Release',
    [ValidateRange(1,65535)][int]$BuildNumber = 1,
    [string]$VCToolsInstallDir
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$originalLibs = $env:hMailServerLibs
$originalOpenSSL = $env:OPENSSL_INCLUDE_PATH
$saved = @{}
Push-Location $root
try {
    if (git status --porcelain) { throw 'Vor einem Release-Build alle Quellaenderungen pruefen und committen.' }
    $env:hMailServerLibs = Join-Path $root 'out\libs'
    $env:OPENSSL_INCLUDE_PATH = $null
    . "$root\build\Find-MsBuild.ps1"
    $msbuild = Find-MsBuild
    if (!$msbuild) { throw 'MSBuild fehlt.' }
    if (!$VCToolsInstallDir) {
        $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
        $installations = & $vswhere -all -products '*' -property installationPath
        foreach ($installation in $installations) {
            $candidate = Get-ChildItem "$installation\VC\Tools\MSVC" -Directory -Filter '14.29.*' -ErrorAction SilentlyContinue |
                Where-Object { Test-Path (Join-Path $_.FullName 'atlmfc\include\atlbase.h') } | Select-Object -First 1
            if ($candidate) { $VCToolsInstallDir = $candidate.FullName; break }
        }
    }
    if (!$VCToolsInstallDir) { throw 'Vollstaendiges v142-Toolset mit ATL fehlt.' }
    $versions = @{}
    & "$root\build\Get-LibraryVersions.ps1" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.+)$') { $versions[$Matches[1]] = $Matches[2] }
    }
    foreach ($folder in @('openssl_dir','boost_dir','postgresql_dir','mariadb_dir','sevenzip_dir')) {
        if (!(Test-Path (Join-Path $env:hMailServerLibs $versions[$folder]))) {
            throw "Abhaengigkeit fehlt: $($versions[$folder]). Mit libraries/build-*.ps1 unter out/libs vorbereiten."
        }
    }
    python pcs/check-integration.py
    if ($LASTEXITCODE) { throw 'PCS-Pruefung fehlgeschlagen.' }
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$PSScriptRoot\tests\Test-IMAPLogging.ps1"
    if ($LASTEXITCODE) { throw 'IMAP logging regression tests failed.' }
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$PSScriptRoot\tests\Test-IMAPMetadata.ps1"
    if ($LASTEXITCODE) { throw 'METADATA protocol tests failed.' }
    $php = Join-Path $root 'out\tools\php\php.exe'
    if (!(Test-Path $php)) { $phpCommand = Get-Command php -ErrorAction SilentlyContinue; if ($phpCommand) { $php = $phpCommand.Source } }
    if (!(Test-Path $php)) { throw 'PHP CLI is required to validate the PCS WebAdmin pages.' }
    foreach ($page in 'hm_smtp.php','hm_logging.php','hm_imap.php') {
        & $php -n -l "$root\hmailserver\source\WebAdmin\$page"
        if ($LASTEXITCODE) { throw "PHP syntax check failed: $page" }
    }
    & $php -n "$PSScriptRoot\tests\webadmin-pcs.php"
    if ($LASTEXITCODE) { throw 'PCS WebAdmin regression checks failed.' }

    $version = (Get-Content VERSION -Raw).Trim()
    $files = @('hmailserver/source/Server/Common/Application/Version.h',
        'hmailserver/installation/section_setup_64.iss', 'hmailserver/source/WebAdmin/include_versioncheck.php')
    foreach ($tool in @('Administrator','DBSetup','DBSetupQuick','DBUpdater','DataDirectorySynchronizer','Shared')) {
        $files += "hmailserver/source/Tools/$tool/Properties/AssemblyInfo.cs"
    }
    foreach ($file in $files) {
        $path = Join-Path $root $file
        $saved[$path] = if (Test-Path -LiteralPath $path) { [IO.File]::ReadAllBytes($path) } else { $null }
    }
    & "$root\build\Set-Version.ps1" -Version $version -Build $BuildNumber
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$root\build\build.ps1" -Configuration $Configuration -NoServiceStop -VCToolsInstallDir $VCToolsInstallDir > "$root\out\server-build.log" 2>&1
    if ($LASTEXITCODE) { throw 'Server-Build fehlgeschlagen: out/server-build.log' }
    & $msbuild 'hmailserver\source\Tools\hMailServer Tools.sln' /m /restore /p:RestorePackagesConfig=true "/p:Configuration=$Configuration" /p:Platform=x64 > "$root\out\tools-build.log" 2>&1
    if ($LASTEXITCODE) { throw 'Tools-Build fehlgeschlagen: out/tools-build.log' }
    & $msbuild 'hmailserver\test\hMailServer Tests.sln' /m /restore /p:RestorePackagesConfig=true "/p:Configuration=$Configuration" /p:Platform=x64 > "$root\out\tests-build.log" 2>&1
    if ($LASTEXITCODE) { throw 'Test-Build fehlgeschlagen: out/tests-build.log' }
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $package = Join-Path $root "out\releases\hMailServer-$version-PCS-$BuildNumber-$stamp"
    $bin = New-Item -ItemType Directory -Force "$package\Bin"
    $server = "$root\hmailserver\source\Server\hMailServer\x64\$Configuration"
    Copy-Item "$server\*.exe", "$server\*.tlb" $bin.FullName
    foreach ($tool in @('Administrator','DBSetup','DBSetupQuick','DBUpdater','DataDirectorySynchronizer')) {
        $toolOutput = "$root\hmailserver\source\Tools\$tool\bin\x64\$Configuration"
        Get-ChildItem $toolOutput -File | Where-Object Extension -In '.exe','.dll','.config' | Copy-Item -Destination $bin.FullName
    }
    $runtimeFiles = @(
        "$($versions['openssl_dir'])\out64\bin\libcrypto-3-x64.dll",
        "$($versions['openssl_dir'])\out64\bin\libssl-3-x64.dll",
        "$($versions['postgresql_dir'])\Release\libpq\libpq.dll",
        "$($versions['mariadb_dir'])\build64\libmariadb\RelWithDebInfo\libmariadb.dll",
        "$($versions['sevenzip_dir'])\7za.exe"
    )
    foreach ($runtime in $runtimeFiles) { Copy-Item (Join-Path $env:hMailServerLibs $runtime) $bin.FullName }
    Copy-Item 'hmailserver\installation\Extras\public_suffix_list.dat' $bin.FullName
    . "$root\build\Get-VCRedistPath.ps1"
    $redist = Get-VCRedistPath -Newest
    if (!$redist) { throw 'Visual-C++-Laufzeit fehlt.' }
    foreach ($dll in @('msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll')) {
        Copy-Item (Join-Path $redist $dll) $bin.FullName
    }
    Copy-Item 'hmailserver\source\DBScripts','hmailserver\source\Addons' $package -Recurse
    Copy-Item 'hmailserver\source\Translations' "$package\Languages" -Recurse
    Copy-Item 'hmailserver\source\Addons\Events' "$package\Events" -Recurse
    Copy-Item 'hmailserver\source\WebAdmin' "$package\PHPWebAdmin" -Recurse
    Copy-Item 'hmailserver\installation\Extras\dh2048.pem' $bin.FullName
    Copy-Item 'hmailserver\installation\SQLCE' "$package\Prerequisites\SQLCE" -Recurse
    Copy-Item 'pcs\README.md' "$package\PCS-README.md"
    Copy-Item 'hmailserver\installation\License.rtf' $package
    Copy-Item 'hmailserver\licenses' $package -Recurse
    Copy-Item 'libraries\License - MariaDB Connector C.md' "$package\licenses"
    Copy-Item (Join-Path $env:hMailServerLibs "$($versions['sevenzip_dir'])\License.txt") "$package\licenses\License - 7-Zip.txt"
    $hashes = Get-ChildItem $package -Recurse -File | ForEach-Object {
        [ordered]@{ file = $_.FullName.Substring($package.Length + 1); sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }
    }
    $metadata = [ordered]@{
        targetWindows = 'Windows 10 or later (x64)'; version = "$version.$BuildNumber"; configuration = $Configuration; architecture = 'x64'
        commit = (git rev-parse HEAD); upstream = (git rev-parse origin/master)
        libraries = $versions; builtUtc = [DateTime]::UtcNow.ToString('o')
        validation = 'Server, tools and regression tests compiled; integration contract checked. Live tests require isolated installation.'
        files = @($hashes)
    }
    $metadata | ConvertTo-Json -Depth 6 | Set-Content "$package\build-manifest.json" -Encoding UTF8
    & git archive --format=zip --output="$package-source.zip" HEAD
    if ($LASTEXITCODE) { throw 'Quellarchiv konnte nicht erstellt werden.' }
    Compress-Archive -Path "$package\*" -DestinationPath "$package.zip"
    Write-Host "Release-Paket: $package.zip"
} finally {
    foreach ($path in $saved.Keys) {
        if ($null -eq $saved[$path]) {
            if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path }
        } else { [IO.File]::WriteAllBytes($path, $saved[$path]) }
    }
    $env:hMailServerLibs = $originalLibs
    $env:OPENSSL_INCLUDE_PATH = $originalOpenSSL
    Pop-Location
}
