param([switch]$LogValues)
$ErrorActionPreference='Stop'
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
& "$PSScriptRoot\New-IsolatedMetadataServer.ps1" -LogValues:$LogValues
$target=(Get-Content "$root\out\metadata-isolated-path.txt" -Raw).Trim()
$expected=Join-Path $target 'Bin\hMailServer.exe'
function Start-TestServer {
    Remove-Item -LiteralPath "$target\Bin\hMailServer.ini.stop" -ErrorAction SilentlyContinue
    $process=Start-Process -FilePath $expected -ArgumentList '/PCSIsolatedTest' -WorkingDirectory "$target\Bin" -WindowStyle Hidden -PassThru
    if($process.WaitForExit(1500)) { throw "Isolated server exit: $($process.ExitCode)" }
    return $process
}
function Stop-TestServer($process) {
    if($process -and !$process.HasExited) {
       $actual=Get-Process -Id $process.Id
       if($actual.Path -ne $expected) { throw 'Refusing to stop unexpected process' }
       New-Item -ItemType File -Path "$target\Bin\hMailServer.ini.stop" -Force | Out-Null
       if (!$process.WaitForExit(15000)) { Stop-Process -Id $process.Id; throw "Isolated test shutdown timed out" }
    }
}
$process=$null
try {
    $process=Start-TestServer
    $arguments=@('-X','utf8',"$PSScriptRoot\test-imap-metadata.py",'--root',$target)
    if($LogValues) { $arguments+='--values' }
    & python @arguments
    if($LASTEXITCODE) { throw 'IMAP wire checks failed' }
    Stop-TestServer $process
    $process=Start-TestServer
    & python -X utf8 "$PSScriptRoot\test-imap-metadata.py" --root $target --persisted
    if($LASTEXITCODE) { throw 'Persistence checks failed' }
} finally { Stop-TestServer $process }
