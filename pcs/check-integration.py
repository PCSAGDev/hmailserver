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
    inventory = json.loads((ROOT / 'pcs/import-manifest.json').read_text())
    assert len([x for x in inventory['changes'] if 'original' in x]) == 15
    for entry in inventory['changes']:
        assert (ROOT / entry['file']).is_file(), entry['file']
    project = (ROOT / 'hmailserver/source/Server/hMailServer/hMailServer.vcxproj').read_text()
    assert '..\\ExternalPickup\\ExternalPickup.cpp' in project
    print('PCS integration: upstream COM layout preserved; DISPIDs unique; all 15 marked blocks and 2 extra source files accounted for.')

if __name__ == '__main__':
    main()
