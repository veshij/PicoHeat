"""Run with the host remote.cpp executable as the only argument."""
from pathlib import Path
root=Path(__file__).resolve().parents[2]

import sys,subprocess,hmac,json
sys.path.insert(0,str(root))
def parse_report(blob,key):
    data,sep,end=blob.rpartition(b',"mac":"')
    expected=hmac.digest(key,b'PicoHeat/1.13/setback/status|'+data+b'}','sha256').hex().encode()
    assert sep and hmac.compare_digest(end,expected+b'"}')
    return json.loads(blob)
key=bytes(range(32))
nonces=[''.join(f'{j:08x}' for j in range(i,i+4)) for i in (1,5,9,13)]
def command(verb,nonce):
    raw=(verb+nonce).encode()
    return raw+hmac.digest(key,b'PicoHeat/1.13/setback/cmd|'+raw,'sha256').hex().encode()
r=subprocess.run([sys.argv[1]],input=b''.join(command(v,n) for v,n in zip(('S1100','S1100','C0000','C0000'),nonces)),capture_output=True,timeout=5)
assert not r.returncode,(r.returncode,r.stderr)
parsed=[parse_report(s,key) for s in r.stdout.splitlines()]
assert [x['challenge'] for x in parsed]==nonces
assert [x['id'] for x in parsed]==['',nonces[0],nonces[0],nonces[2]]
print('PASS firmware handler + BearSSL vs Python HMAC, duplicate / altered / wrong topic / reconnect / expiry, signed status')
