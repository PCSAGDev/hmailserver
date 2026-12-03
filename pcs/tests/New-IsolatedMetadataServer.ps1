param([switch]$LogValues)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (Test-Path "$env:ProgramData\hMailServer\hMailServer.ini") { throw 'Global hMailServer.ini exists; isolated /Debug start is unsafe.' }
$target = Join-Path $root ('out\metadata-isolated-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $target | Out-Null
foreach ($dir in 'Bin','Data','Logs','Temp','Events','Database') { New-Item -ItemType Directory (Join-Path $target $dir) | Out-Null }
$release = Get-ChildItem "$root\out\releases" -Directory | Where-Object { Test-Path "$($_.FullName)\Bin\hMailServer.exe" } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (!$release) { throw "A PCS release is required for runtime dependencies." }
Copy-Item "$($release.FullName)\Bin\*" "$target\Bin"
# Use the currently pinned native libraries, not potentially older release DLLs.
$versions=@{}
& "$root\build\Get-LibraryVersions.ps1" | ForEach-Object { if ($_ -match '^([^=]+)=(.+)$') { $versions[$Matches[1]]=$Matches[2] } }
$libs=Join-Path $root 'out\libs'
Copy-Item "$libs\$($versions['openssl_dir'])\out64\bin\libcrypto-3-x64.dll","$libs\$($versions['openssl_dir'])\out64\bin\libssl-3-x64.dll" "$target\Bin" -Force
Copy-Item "$libs\$($versions['postgresql_dir'])\Release\libpq\libpq.dll" "$target\Bin" -Force
Copy-Item "$libs\$($versions['mariadb_dir'])\build64\libmariadb\RelWithDebInfo\libmariadb.dll" "$target\Bin" -Force
Copy-Item "$root\hmailserver\source\Server\hMailServer\x64\Release\hMailServer.exe" "$target\Bin\hMailServer.exe" -Force
Copy-Item "$root\hmailserver\source\Translations" "$target\Languages" -Recurse
Copy-Item "$root\hmailserver\source\DBScripts" "$target\DBScripts" -Recurse
Add-Type -Path 'C:\Program Files\Microsoft SQL Server Compact Edition\v4.0\Desktop\System.Data.SqlServerCe.dll'
$connectionString = "Data Source=$target\Database\metadata.sdf;Max Database Size=256"
$engine = New-Object System.Data.SqlServerCe.SqlCeEngine($connectionString)
$engine.CreateDatabase(); $engine.Dispose()
$db = New-Object System.Data.SqlServerCe.SqlCeConnection($connectionString)
$db.Open()
function Exec([string]$sql) { $q=$db.CreateCommand(); try { $q.CommandText=$sql; [void]$q.ExecuteNonQuery() } finally { $q.Dispose() } }
$source = [IO.File]::ReadAllText("$root\hmailserver\source\DBScripts\CreateTablesMSSQL.sql")
foreach ($part in ($source -split "`r`n`r`n")) {
    $sql = $part.Trim()
    if (!$sql -or $sql -match '^(?i)if ' -or $sql -match '(?i)CREATE PROC') { continue }
    $sql=$sql -replace '(?i) CLUSTERED ', ' ' -replace "`t",' ' -replace ' varchar',' nvarchar'
    Exec $sql
}
function Insert-Object([string]$table,[string]$identity,[hashtable]$values) {
    $q=$db.CreateCommand(); $q.CommandText="select COLUMN_NAME, DATA_TYPE from INFORMATION_SCHEMA.COLUMNS where TABLE_NAME = '$table' order by ORDINAL_POSITION"
    $reader=$q.ExecuteReader(); $columns=@(); $types=@(); while($reader.Read()) { if($reader.GetString(0) -ne $identity) { $columns += $reader.GetString(0); $types += $reader.GetString(1) } }; $reader.Close(); $q.Dispose()
    $insert=$db.CreateCommand(); $names=@(); $index=0
    foreach($column in $columns) {
        $parameter='@p'+$index; $names += $parameter
        $value=if($values.ContainsKey($column)) { $values[$column] } elseif($types[$index] -match 'char|text') { '' } elseif($types[$index] -eq 'datetime') { [datetime]'2026-01-01' } else { 0 }
        [void]$insert.Parameters.AddWithValue($parameter,$value); ++$index
    }
    $insert.CommandText="insert into $table ("+($columns -join ',')+") values ("+($names -join ',')+")"; [void]$insert.ExecuteNonQuery(); $insert.Dispose()
}
Insert-Object hm_domains domainid @{domainname='metadata.test';domainactive=1}
foreach($name in 'alice','bob') {
    Insert-Object hm_accounts accountid @{accountdomainid=1;accountaddress="$name@metadata.test";accountpassword='098f6bcd4621d373cade4e832627b4f6';accountpwencryption=2;accountactive=1;accountadminlevel=0}
}
foreach($account in 1,2) { Insert-Object hm_imapfolders folderid @{folderaccountid=$account;folderparentid=-1;foldername='INBOX';folderissubscribed=1;folderuidvalidity=1} }
# Exercise the real 5713 -> 5714 migration in this disposable database too.
Exec 'drop table hm_pcs_metadata'
Exec "delete from hm_settings where settingname='PcsIMAPMetadataEnabled'"
Exec 'update hm_dbversion set value=5713'
foreach ($part in ([IO.File]::ReadAllText("$root\hmailserver\source\DBScripts\Upgrade5713to5714MSSQLCE.sql") -split "`r`n`r`n")) {
    if ($part.Trim()) { Exec $part.Trim() }
}
$mask = if ($LogValues) { 1121 } else { 97 }
Exec "update hm_settings set settinginteger=$mask where settingname='logging'"
Exec "update hm_settings set settingstring='PCS isolated METADATA' where settingname='welcomeimap'"
Exec 'delete from hm_tcpipports'
Exec 'insert into hm_tcpipports (portprotocol,portnumber,portaddress1,portaddress2,portconnectionsecurity,portsslcertificateid) values (5,11430,2130706433,NULL,0,0)'
Exec "update hm_settings set settinginteger=0 where settingname in ('protocolsmtp','protocolpop3')"
$db.Close(); $db.Dispose()
@"
[Directories]
ProgramFolder=$target
DataFolder=$target\Data
LogFolder=$target\Logs
TempFolder=$target\Temp
EventFolder=$target\Events
DatabaseFolder=$target\Database
[Database]
Type=MSSQLCE
Database=metadata
Password=
Passwordencryption=0
Internal=1
ConnectionAttempts=1
[Security]
AdministratorPassword=unusable-test-password
[Settings]
DisableIPv6=1
[PCSTest]
Enabled=1
"@ | Set-Content "$target\Bin\hMailServer.ini" -Encoding ASCII
$target | Set-Content "$root\out\metadata-isolated-path.txt" -Encoding ASCII
Write-Output $target
