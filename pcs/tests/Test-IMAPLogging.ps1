$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$root = Split-Path -Parent $root
Push-Location $root
try {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'C++ build tools missing.' }
    New-Item -ItemType Directory -Force out\tests | Out-Null
    $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    $command = 'call "' + $vcvars + '" >nul && cl /nologo /EHsc /std:c++14 pcs\tests\imap-sent-log-policy.cpp /Fo:out\tests\imap-sent-log-policy.obj /Fe:out\tests\imap-sent-log-policy.exe && out\tests\imap-sent-log-policy.exe'
    & cmd.exe /d /c $command
    if ($LASTEXITCODE) { throw "IMAP policy tests failed (exit $LASTEXITCODE)." }
} finally { Pop-Location }
