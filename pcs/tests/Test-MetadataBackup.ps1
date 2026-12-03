# Runs the actual built-in 7z/XML backup and restore against a disposable SQLCE database.
$ErrorActionPreference='Stop'
. "$PSScriptRoot\New-IsolatedMetadataServer.ps1"
$target=(Get-Content "$root\out\metadata-isolated-path.txt" -Raw).Trim()
$backupDir=Join-Path $target 'Temp\MetadataBackup'
New-Item -ItemType Directory $backupDir | Out-Null
$ini=Join-Path $target 'Bin\hMailServer.ini'
$initialIni=[IO.File]::ReadAllText($ini)
$exe=Join-Path $target 'Bin\hMailServer.exe'
$zip=Join-Path $target 'Bin\7za.exe'
$checks=0
function Assert($condition,[string]$message) { if(!$condition) { throw $message }; $script:checks++ }
function Open-Database {
    $script:db=New-Object System.Data.SqlServerCe.SqlCeConnection($connectionString); $script:db.Open()
}
function Close-Database { $script:db.Close(); $script:db.Dispose() }
function Scalar([string]$sql) { $q=$db.CreateCommand(); try { $q.CommandText=$sql; return $q.ExecuteScalar() } finally { $q.Dispose() } }
function Run-Action([string]$action,[int]$options=7,[bool]$success=$true) {
    [IO.File]::WriteAllText($ini,$initialIni+"`r`nBackupAction=$action`r`nBackupOptions=$options`r`n")
    $p=Start-Process $exe -ArgumentList '/PCSIsolatedTest' -WorkingDirectory "$target\Bin" -WindowStyle Hidden -PassThru
    if(!$p.WaitForExit(30000)) {
        if((Get-Process -Id $p.Id).Path -ne $exe) { throw 'Unexpected process path' }
        Stop-Process -Id $p.Id; throw 'Isolated backup test timed out'
    }
    $p.Refresh()
    $result=Get-Content "$backupDir\result.txt" -Raw -ErrorAction SilentlyContinue
    Assert (($p.ExitCode -eq 0) -eq $success) "Action $action exit $($p.ExitCode): $result"
}
function Add-Metadata([long]$scope,[long]$owner,[string]$name,[byte[]]$bytes) {
    $q=$db.CreateCommand()
    try {
        $q.CommandText='insert into hm_pcs_metadata (scopeid,ownerid,entryname,entryvalue) values (@s,@o,@n,@v)'
        [void]$q.Parameters.AddWithValue('@s',$scope); [void]$q.Parameters.AddWithValue('@o',$owner); [void]$q.Parameters.AddWithValue('@n',$name)
        $hex=([BitConverter]::ToString($bytes)).Replace('-','').ToLowerInvariant()
        $parameter=$q.Parameters.Add('@v',[System.Data.SqlDbType]::NText); $parameter.Value=$hex
        [void]$q.ExecuteNonQuery()
    } finally { $q.Dispose() }
}
function Pack-XML([string]$xml) {
    [IO.File]::WriteAllText("$backupDir\hMailServerBackup.xml",$xml,[Text.Encoding]::Unicode)
    if(Test-Path "$backupDir\restore.7z") { Remove-Item -LiteralPath "$backupDir\restore.7z" }
    & $zip a "$backupDir\restore.7z" "$backupDir\hMailServerBackup.xml" | Out-Null
    if($LASTEXITCODE) { throw '7z packing failed' }
}
function Snapshot {
    $q=$db.CreateCommand(); $q.CommandText='select scopeid,ownerid,entryname,entryvalue from hm_pcs_metadata order by scopeid,ownerid,entryname'
    $r=$q.ExecuteReader(); $lines=@()
    while($r.Read()) { $lines+=([string]$r.GetValue(0)+'|'+$r.GetValue(1)+'|'+$r.GetValue(2)+'|'+$r.GetValue(3)) }
    $r.Close(); $q.Dispose(); return ($lines -join "`n")
}
Open-Database
try {
    Insert-Object hm_imapfolders folderid @{folderaccountid=1;folderparentid=1;foldername='A & B ü';folderissubscribed=1;folderuidvalidity=1}
    Insert-Object hm_imapfolders folderid @{folderaccountid=0;folderparentid=-1;foldername='Public';folderissubscribed=1;folderuidvalidity=1}
    Insert-Object hm_imapfolders folderid @{folderaccountid=0;folderparentid=4;foldername='Unterordner';folderissubscribed=1;folderuidvalidity=1}
    Add-Metadata 0 0 '/shared/comment' ([Text.Encoding]::UTF8.GetBytes('Server <&>'))
    Add-Metadata 0 0 '/shared/admin' ([Text.Encoding]::UTF8.GetBytes('mailto:admin@metadata.test'))
    Add-Metadata 0 1 '/private/comment' ([Text.Encoding]::UTF8.GetBytes('alice server'))
    Add-Metadata 0 2 '/private/comment' ([Text.Encoding]::UTF8.GetBytes('bob server'))
    Add-Metadata 1 0 '/shared/comment' ([byte[]](0,255,13,10,38))
    Add-Metadata 1 1 '/private/comment' ([byte[]]@())
    Add-Metadata 3 1 '/private/comment' ([Text.Encoding]::UTF8.GetBytes('nested'))
    Add-Metadata 5 0 '/shared/comment' ([Text.Encoding]::UTF8.GetBytes('public'))
    Add-Metadata 5 1 '/private/comment' ([Text.Encoding]::UTF8.GetBytes('alice public'))
    Add-Metadata 5 2 '/private/comment' ([byte[]]::new(65536))
} finally { Close-Database }
Run-Action backup
$archive=Get-ChildItem "$backupDir\HMBackup*.7z" | Select-Object -First 1
Assert ($null -ne $archive) 'No backup archive created'
& $zip x $archive.FullName "-o$backupDir" -y | Out-Null
if($LASTEXITCODE) { throw '7z extraction failed' }
$original=[IO.File]::ReadAllText("$backupDir\hMailServerBackup.xml")
[xml]$xml=$original
Assert ($xml.Backup.PCSMetadata.Version -eq '1') 'METADATA absent from built-in backup'
Assert (@($xml.SelectNodes('//PCSMetadata/Scope/Entry')).Count -eq 10) 'Wrong backup entry count'
Assert ($original.Contains('00ff0d0a26')) 'Binary bytes missing'
Pack-XML $original
# Normal restore drops/recreates accounts/folders: IDs must change, metadata must follow.
Run-Action restore
Open-Database
try {
    $alice=[long](Scalar "select accountid from hm_accounts where accountaddress='alice@metadata.test'")
    $bob=[long](Scalar "select accountid from hm_accounts where accountaddress='bob@metadata.test'")
    $inbox=[long](Scalar "select folderid from hm_imapfolders where folderaccountid=$alice and foldername='INBOX'")
    $nested=[long](Scalar "select folderid from hm_imapfolders where folderaccountid=$alice and foldername='A & B ü'")
    $public=[long](Scalar "select folderid from hm_imapfolders where folderaccountid=0 and foldername='Unterordner'")
    Assert ($alice -gt 2 -and $bob -gt 2 -and $inbox -gt 5) 'Restore did not exercise changed IDs'
    Assert ((Scalar 'select count(*) from hm_pcs_metadata') -eq 10) 'Entries lost during restore'
    Assert ((Scalar "select entryvalue from hm_pcs_metadata where scopeid=$inbox and ownerid=0") -eq '00ff0d0a26') 'Binary value changed'
    Assert ((Scalar "select entryvalue from hm_pcs_metadata where scopeid=$inbox and ownerid=$alice") -eq '') 'Empty value lost'
    Assert ((Scalar "select entryvalue from hm_pcs_metadata where scopeid=$nested and ownerid=$alice") -eq '6e6573746564') 'Nested folder mapping wrong'
    Assert ((Scalar "select entryvalue from hm_pcs_metadata where scopeid=$public and ownerid=$alice") -eq '616c696365207075626c6963') 'Public private owner mapping wrong'
    Assert ((Scalar "select entryvalue from hm_pcs_metadata where scopeid=$public and ownerid=$bob").Length -eq 131072) '64 KiB value truncated'
    Add-Metadata 0 0 '/shared/added' ([byte[]](1))
    Add-Metadata 0 $alice '/private/keep' ([byte[]](2))
    $before=Snapshot
} finally { Close-Database }
# Malformed values must be rejected before domains/accounts are deleted.
Pack-XML ($original.Replace('00ff0d0a26','zz'))
Run-Action restore 7 $false
Open-Database
try { Assert ((Snapshot) -eq $before) 'Invalid XML modified metadata'; Assert ((Scalar "select accountid from hm_accounts where accountaddress='alice@metadata.test'") -eq $alice) 'Validation ran too late' } finally { Close-Database }
foreach($variant in 'duplicate','namespace','version','oversized') {
    [xml]$invalid=$original
    $scope=$invalid.Backup.PCSMetadata.Scope | Select-Object -First 1
    switch($variant) {
        'duplicate' { [void]$scope.AppendChild($scope.SelectSingleNode("Entry").CloneNode($true)) }
        'namespace' { $scope.SetAttribute('Owner','alice@metadata.test') }
        'version' { $invalid.Backup.PCSMetadata.SetAttribute('Version','99') }
        'oversized' { $scope.SelectSingleNode("Entry").SetAttribute('ValueHex',('00' * 65537)) }
    }
    Pack-XML $invalid.OuterXml
    Run-Action restore 7 $false
    Open-Database
    try { Assert ((Snapshot) -eq $before) "Invalid $variant modified metadata" } finally { Close-Database }
}
# Settings-only restore replaces shared server entries, preserves every private/mailbox entry.
Pack-XML $original
Run-Action restore 1
Open-Database
try {
    Assert ((Scalar "select count(*) from hm_pcs_metadata where entryname='/shared/added'") -eq 0) 'Stale shared server value survived'
    Assert ((Scalar "select count(*) from hm_pcs_metadata where entryname='/private/keep'") -eq 1) 'Settings restore erased private server value'
    Assert ((Scalar 'select count(*) from hm_pcs_metadata where scopeid<>0') -eq 6) 'Settings-only restore modified mailbox metadata'
    $before=Snapshot
} finally { Close-Database }
# Legacy XML has no metadata section: leave retained scopes untouched.
[xml]$legacy=$original
[void]$legacy.Backup.RemoveChild($legacy.Backup.PCSMetadata)
Pack-XML $legacy.OuterXml
Run-Action restore 1
Open-Database
try { Assert ((Snapshot) -eq $before) 'Legacy backup unexpectedly cleared metadata' } finally { Close-Database }
# Empty present section is authoritative, unlike an absent legacy section.
[xml]$empty=$original
foreach($scope in @($empty.Backup.PCSMetadata.Scope)) { [void]$empty.Backup.PCSMetadata.RemoveChild($scope) }
Pack-XML $empty.OuterXml
Run-Action restore 1
Open-Database
try {
    Assert ((Scalar 'select count(*) from hm_pcs_metadata where scopeid=0 and ownerid=0') -eq 0) 'Empty backup did not clear selected scope'
    Assert ((Scalar 'select count(*) from hm_pcs_metadata where ownerid<>0') -eq 7) 'Empty settings backup erased private entries'
} finally { Close-Database }
# A settings-only source backup must not contain private or mailbox metadata.
Run-Action backup 1
$archive=Get-ChildItem "$backupDir\HMBackup*.7z" | Sort-Object LastWriteTime -Descending | Select-Object -First 1
& $zip x $archive.FullName "-o$backupDir" -y | Out-Null
if($LASTEXITCODE) { throw '7z extraction failed' }
[xml]$partial=[IO.File]::ReadAllText("$backupDir\hMailServerBackup.xml")
Assert ($partial.Backup.PCSMetadata.Options -eq '1') 'Wrong backup selection stored'
Assert (@($partial.SelectNodes('//PCSMetadata/Scope')).Count -eq 0) 'Unselected private/mailbox values exported'
Write-Output "$checks isolated XML backup/restore checks passed."
