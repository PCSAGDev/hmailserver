[CmdletBinding()]
param([switch]$Build)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    $branch = git branch --show-current
    if ($branch -ne 'pcs/main') { throw 'Bitte zuerst git switch pcs/main ausfuehren.' }
    if (git status --porcelain) { throw 'Arbeitsverzeichnis nicht sauber: Aenderungen zuerst pruefen und committen.' }
    git fetch origin
    if ($LASTEXITCODE -ne 0) { throw 'Upstream konnte nicht geladen werden.' }
    $target = git rev-parse origin/master
    python pcs/check-metadata-upstream.py
    if ($LASTEXITCODE -ne 0) { throw "PCS METADATA: upstream schema needs an explicit migration before merge." }
    git merge --no-edit origin/master
    if ($LASTEXITCODE -ne 0) {
        throw 'Merge-Konflikte: git status pruefen, Konflikte aufloesen, git add und git commit. Alternativ git merge --abort. Keine Konfliktseite automatisch uebernehmen.'
    }
    python pcs/check-integration.py
    if ($LASTEXITCODE -ne 0) { throw 'PCS-Vertragspruefung fehlgeschlagen; vor dem Build korrigieren.' }
    Write-Host "PCS ist mit Upstream $target zusammengefuehrt. Regressionstests vor Freigabe ausfuehren."
    if ($Build) {
        & "$PSScriptRoot/Build.ps1"
        if ($LASTEXITCODE -ne 0) { throw 'Build fehlgeschlagen.' }
    }
} finally { Pop-Location }
