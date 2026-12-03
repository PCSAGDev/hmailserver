"""Checks the PCS/upstream integration contract; no server or database is touched."""
import json
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

def settings_methods(text):
    body = text.split('interface IInterfaceSettings : IDispatch{', 1)[1].split('\n};', 1)[0]
    return re.findall(r'\[([^\]\n]+)\]\s*HRESULT\s+(\w+)\s*\(', body)

def main():
    path = 'hmailserver/source/Server/hMailServer/hMailServer.idl'
    local = settings_methods((ROOT / path).read_text())
    upstream = settings_methods(subprocess.check_output(['git', 'show', 'origin/master:' + path], cwd=ROOT, text=True))
    # COM vtable order of all upstream methods must remain unchanged, with PCS appended.
    assert local[:len(upstream)] == upstream, 'Upstream COM layout changed: review PCS append position'
    ids = {}
    for attrs, name in local:
        number = int(re.search(r'\bid\((\d+)\)', attrs).group(1))
        assert ids.setdefault(number, name) == name, f'COM DISPID collision: {number}'
    assert ids[10001] == 'SMTPPickupDirEnabled'
    assert ids[10002] == 'SMTPPickupDirPath'
    def logging_methods(text):
        body = text.split('interface IInterfaceLogging : IDispatch', 1)[1].split('};', 1)[0]
        return re.findall(r'\[([^\]\n]+)\]\s*HRESULT\s+(\w+)\s*\(', body)
    current_logging = logging_methods((ROOT / path).read_text())
    upstream_logging = logging_methods(subprocess.check_output(['git', 'show', 'origin/master:' + path], cwd=ROOT, text=True))
    assert current_logging[:len(upstream_logging)] == upstream_logging, 'Upstream logging COM layout changed'
    logging_ids = {}
    for attrs, name in current_logging:
        number = int(re.search(r'\bid\((\d+)\)', attrs).group(1))
        assert logging_ids.setdefault(number, name) == name, f'Logging DISPID collision: {number}'
    assert logging_ids[10001] == 'LogSendFetch'
    for provider in ['MYSQL', 'MSSQL', 'PGSQL']:
        raw = (ROOT / f'hmailserver/source/DBScripts/CreateTables{provider}.sql').read_bytes().decode('utf-8-sig')
        separator = ';\r\n\r\n' if provider == 'PGSQL' else '\r\n\r\n'
        commands = raw.split(separator)
        for name in ['SmtpPickupDirEnable', 'SmtpPickupDirPath']:
            matches = [c for c in commands if "'" + name + "'" in c]
            assert len(matches) == 1 and matches[0].strip().startswith('insert into hm_settings'), (provider, name)
            assert matches[0].lower().count('insert into') == 1, 'SQL statements are not separated'
    import runpy
    runpy.run_path(str(ROOT / 'pcs/check-metadata-upstream.py'), run_name='__main__')
    assert ids[10003] == 'IMAPMetadataEnabled'
    assert ids[10004] == 'IMAPMetadataServerComment'
    assert ids[10005] == 'IMAPMetadataServerAdmin'
    assert logging_ids[10002] == 'LogMetadataValues'
    logger_path = 'hmailserver/source/Server/Common/Application/Logger.h'
    upstream_logger = subprocess.check_output(['git', 'show', 'origin/master:' + logger_path], cwd=ROOT, text=True)
    assert not re.search(r'=\s*(512|1024)\b', upstream_logger), 'Upstream logging bit collision'
    logger = (ROOT / logger_path).read_text()
    assert 'LSIMAPMetadataValues = 1024' in logger and 'LSIMAPSendFetch = 512' in logger
    server = ROOT / 'hmailserver/source/Server'
    assert 'METADATA' in (server / 'IMAP/IMAPCommandCapability.cpp').read_text()
    assert 'HandleMetadataLine_(Request)' in (server / 'IMAP/IMAPConnection.cpp').read_text()
    assert 'EnqueueReadBytes' in (server / 'Common/TCPIP/TCPConnection.cpp').read_text()
    assert 'PersistentIMAPMetadata::DeleteFolder' in (server / 'Common/Persistence/PersistentIMAPFolder.cpp').read_text()
    assert 'PersistentIMAPMetadata::DeleteAccount' in (server / 'Common/Persistence/PersistentAccount.cpp').read_text()
    assert 'LogPreview' in (server / 'IMAP/IMAPMetadataSession.cpp').read_text()
    for provider in ['MySQL','MSSQL','MSSQLCE','PGSQL']:
        migration = (ROOT / f'hmailserver/source/DBScripts/Upgrade5713to5714{provider}.sql').read_text()
        assert 'create table hm_pcs_metadata' in migration and 'PcsIMAPMetadataEnabled' in migration
        assert migration.rstrip().endswith('update hm_dbversion set value = 5714;')
    for provider in ['MYSQL','MSSQL','PGSQL']:
        schema = (ROOT / f'hmailserver/source/DBScripts/CreateTables{provider}.sql').read_text()
        assert 'create table hm_pcs_metadata' in schema and 'values (5714)' in schema
    persistence = (server / 'Common/Persistence/PersistentIMAPMetadata.cpp').read_text()
    assert 'TryExecute(Prepare(q)' in persistence and 'TryOpen(conn,Prepare(q)' in persistence
    assert 'conn->Execute(q' not in persistence, 'Transaction must not reconnect/retry individual statements'
    backup = (server / 'Common/Application/BackupExecuter.cpp').read_text()
    assert 'PersistentIMAPMetadata::XMLStore(pBackupNode, backup_mode_)' in backup
    assert backup.index('PersistentIMAPMetadata::XMLValidate') < backup.index('pDomains->DeleteAll()')
    assert backup.index('PersistentIMAPMetadata::XMLLoad') > backup.index('Configuration::Instance()->XMLLoad')
    for token in ['PCSMetadata', 'ValueHex', 'MetadataIdentity', 'options &= savedOptions', 'objects.Resolve']:
        assert token in persistence, f'METADATA XML contract missing: {token}'
    session = (server / 'IMAP/IMAPMetadataSession.cpp').read_text()
    assert 'GetLogIMAPMetadataValues()' in session and 'loggedEntries++ >= 8' in session
    web = ROOT / 'hmailserver/source/WebAdmin'
    for page, token in [('hm_smtp.php','SMTPPickupDirPath'),('hm_logging.php','LogMetadataValues'),('hm_imap.php','IMAPMetadataEnabled')]:
        content = (web / page).read_text()
        assert token in content and 'PrintHiddenCsrfToken' in content and 'hmailGetAdminLevel() != 2' in content
    inventory = json.loads((ROOT / 'pcs/import-manifest.json').read_text())
    assert len([x for x in inventory['changes'] if 'original' in x]) == 15
    for entry in inventory['changes']:
        assert (ROOT / entry['file']).is_file(), entry['file']
    project = (ROOT / 'hmailserver/source/Server/hMailServer/hMailServer.vcxproj').read_text()
    assert '..\\ExternalPickup\\ExternalPickup.cpp' in project
    print('PCS integration: upstream COM layout preserved; DISPIDs unique; all 15 marked blocks and 2 extra source files accounted for.')

if __name__ == '__main__':
    main()
