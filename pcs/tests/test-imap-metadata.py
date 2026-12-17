"""Wire regression checks for the disposable /PCSIsolatedTest instance only."""
import argparse, socket, re, time
from pathlib import Path
parser=argparse.ArgumentParser()
parser.add_argument('--root',required=True,type=Path)
parser.add_argument('--values',action='store_true')
parser.add_argument('--persisted',action='store_true')
args=parser.parse_args()
assert args.root.resolve().parent.name=='out' and args.root.name.startswith('metadata-isolated-')
checks=0
def check(value,why):
 global checks
 checks+=1
 if not value: raise AssertionError(why)
class Client:
 def __init__(self,user=None):
  self.s=socket.create_connection(('127.0.0.1',11430),timeout=10);self.s.settimeout(10);self.f=self.s.makefile('rb');self.seq=0
  check(self.f.readline()==b'* OK PCS isolated METADATA\r\n','Not the isolated test server')
  if user:self.ok(b'LOGIN '+user.encode()+b'@metadata.test test')
 def close(self):self.f.close();self.s.close()
 def send(self,s):self.s.sendall(s)
 def until(self,tag):
  out=b''
  while True:
   line=self.f.readline()
   if not line:raise AssertionError('Unexpected EOF')
   out+=line
   if line.startswith(tag+b' '):return out
 def command(self,s):
  self.seq+=1;tag=('T'+str(self.seq)).encode();self.send(tag+b' '+s+b'\r\n');return self.until(tag)
 def ok(self,s):
  out=self.command(s);check(re.search(rb'T\d+ OK ',out) is not None,repr(out));return out
with_log_marker=b'PCS_METADATA_VALUE_MARKER'
a=Client('alice')
if args.persisted:
 check(b'persist-me' in a.ok(b'GETMETADATA INBOX /private/vendor/pcsag/persist'),'Persistence across process restart')
 a.close();print(f'{checks} persistence checks passed');raise SystemExit
b=Client('bob');unauth=Client()
check(b' METADATA' in unauth.ok(b'CAPABILITY'),'capability')
check(b' NO ' in unauth.command(b'GETMETADATA "" /shared/comment'),'authentication')
unauth.close()
a.ok(b'SETMETADATA INBOX (/PRIVATE/COMMENT "hello" /private/vendor/pcsag/a "child" /private/vendor/pcsag/a/b "grandchild")')
check(b'{5}\r\nhello' in a.ok(b'GETMETADATA INBOX /private/comment'),'case-insensitive lookup')
check(b'LONGENTRIES 5' in a.ok(b'GETMETADATA (MAXSIZE 4) INBOX /private/comment'),'MAXSIZE')
check(b'grandchild' not in a.ok(b'GETMETADATA (DEPTH 1) INBOX /private/vendor/pcsag'),'DEPTH 1')
check(b'grandchild' in a.ok(b'GETMETADATA (DEPTH infinity) INBOX /private/vendor/pcsag'),'DEPTH infinity')
a.ok(b'SETMETADATA "" (/private/comment "alice-secret")')
check(b'alice-secret' not in b.ok(b'GETMETADATA "" /private/comment'),'private isolation')
check(b' NO ' in a.command(b'SETMETADATA "" (/private/comment "changed" /shared/admin "mailto:bad@example.test")'),'server restriction')
check(b'alice-secret' in a.ok(b'GETMETADATA "" /private/comment'),'atomic denied update')
a.send(b'L SETMETADATA INBOX (/private/comment ~{5}\r\n');check(a.f.readline().startswith(b'+'),'literal continuation')
a.send(b'x\0\r\n\xff)\r\nP NOOP\r\n');check(b'L OK' in a.until(b'L'),'binary write');check(b'P OK' in a.until(b'P'),'pipeline survives')
check(b'~{5}\r\nx\0\r\n\xff' in a.ok(b'GETMETADATA INBOX /private/comment'),'binary round-trip')
a.send(b'Z SETMETADATA INBOX (/private/comment {0}\r\n');check(a.f.readline().startswith(b'+'),'zero literal continuation');a.send(b')\r\n');check(b'Z OK' in a.until(b'Z'),'zero literal')
check(b'{0}\r\n' in a.ok(b'GETMETADATA INBOX /private/comment'),'empty differs from NIL')
a.ok(b'SETMETADATA INBOX (/private/comment NIL)');check(b'NIL' in a.ok(b'GETMETADATA INBOX /private/comment'),'deletion')
value='Grüße\r\n世界'.encode()
a.send(b'U SETMETADATA {5}\r\n');check(a.f.readline().startswith(b'+'),'mailbox literal');a.send(b'INBOX (/private/comment {'+str(len(value)).encode()+b'}\r\n');check(a.f.readline().startswith(b'+'),'second literal');a.send(value+b')\r\n');check(b'U OK' in a.until(b'U'),'UTF8 write')
check(value in a.ok(b'GETMETADATA INBOX /private/comment'),'UTF8 multiline octets')
a.ok(b'CREATE MetadataOld');a.ok(b'SETMETADATA MetadataOld (/shared/comment "folder-value")');a.ok(b'RENAME MetadataOld MetadataNew')
check(b'folder-value' in a.ok(b'GETMETADATA MetadataNew /shared/comment'),'rename identity');a.ok(b'DELETE MetadataNew');a.ok(b'CREATE MetadataNew')
check(b'folder-value' not in a.ok(b'GETMETADATA MetadataNew /shared/comment'),'no stale metadata after recreate')
a.ok(b'DELETE MetadataNew')
a.send(b'X SETMETADATA INBOX (/private/comment {65537}\r\n');check(b'METADATA MAXSIZE 65536' in a.until(b'X'),'size limit');a.ok(b'NOOP')
a.ok(b'SETMETADATA INBOX (/private/comment "before")')
entries=b''.join(b' /private/vendor/pcsag/n'+str(i).encode()+b' "v"' for i in range(128))
check(b'METADATA TOOMANY' in a.command(b'SETMETADATA INBOX (/private/comment "changed"'+entries+b')'),'entry limit')
check(b'before' in a.ok(b'GETMETADATA INBOX /private/comment'),'atomic limit failure')
# At least 1024 bytes required; exercise the configured maximum and text log truncation.
large=with_log_marker+b'x'*(65536-len(with_log_marker))
a.send(b'B SETMETADATA INBOX (/private/comment {65536}\r\n');check(a.f.readline().startswith(b'+'),'large literal continuation');a.send(large+b')\r\n');check(b'B OK' in a.until(b'B'),'64 KiB value stored')
response=a.ok(b'GETMETADATA INBOX /private/comment')
check(large in response,'64 KiB storage round-trip: response bytes='+str(len(response))+' prefix='+repr(response[:100]))
a.ok(b'SETMETADATA INBOX (/private/vendor/pcsag/persist "persist-me")')
# Cross the 1 MiB pause threshold, then verify pipelining and the PCS logging policy.
message=b'Subject: PCS FETCH\r\n\r\n'+(b'z'*1022+b'\r\n')*600
for n in range(3):
 tag=b'APP'+str(n).encode()
 a.send(tag+b' APPEND INBOX {'+str(len(message)).encode()+b'}\r\n')
 check(a.f.readline().startswith(b'+'),'APPEND continuation')
 a.send(message+b'\r\n')
 check(tag+b' OK' in a.until(tag),'APPEND completed')
a.ok(b'SELECT INBOX')
for cmd in (b'FETCH',b'UID FETCH'):
 a.send(b'F1 '+cmd+b' 1:* (UID BODY.PEEK[])\r\nF2 NOOP\r\n')
 lines=[]
 while True:
  line=a.f.readline()
  if not line: raise AssertionError('EOF during FETCH')
  lines.append(line)
  if line.startswith(b'F2 '): break
 data=b''.join(lines)
 check(data.count(message)==3,'all three FETCH literals delivered intact')
 check(data.count(b'F1 OK ')==1 and lines[-1].startswith(b'F2 OK'),'FETCH completion before NOOP')
check(b' BAD ' in a.command(b'FETCH 1::2 FLAGS'),'invalid message set rejected')
check(b'persist-me' in a.ok(b'GETMETADATA INBOX /private/vendor/pcsag/persist'),'METADATA after resumed FETCH')
a.close();b.close()
time.sleep(.5)
logs='\n'.join(p.read_text(encoding='utf-8',errors='replace') for p in (args.root/'Logs').glob('*.log'))
check('F1 OK FETCH completed' in logs and 'F1 OK UID completed' in logs,'FETCH completions logged')
check(('SENT: * 1 FETCH (' in logs)==args.values,'FETCH data follows logging preference across pauses')
check((with_log_marker.decode() in logs)==args.values,'Logging opt-in independent of Debug')
if args.values:
 check('<binary 5 bytes>' in logs,'Binary values masked')
 check('[truncated]' in logs,'Long values truncated')
 check('x'*300 not in logs,'No full large text in logs')
check(not list((args.root/'Logs').glob('ERROR*')),'No server error log')
print(f'{checks} isolated IMAP/METADATA wire and logging checks passed (values={args.values}).')
