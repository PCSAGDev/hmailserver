"""Stop before a merge can silently reuse the PCS database schema version."""
import re
import subprocess
path = 'hmailserver/source/Server/Common/Application/Constants.h'
upstream = subprocess.check_output(['git', 'show', 'origin/master:' + path], text=True)
version = int(re.search(r'REQUIRED_DB_VERSION\s+(\d+)', upstream).group(1))
assert version == 5713, ('Upstream database schema changed to %s. PCS uses 5714 for METADATA; '
                       'design an explicit migration preserving existing PCS databases before merging.' % version)
print('METADATA upstream schema compatibility checked (upstream 5713 / PCS 5714).')
