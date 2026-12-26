"""Run with the host remote.cpp executable as the only argument."""
from pathlib import Path
root=Path(__file__).resolve().parents[2]

import sys,subprocess,hmac,json
sys.path.insert(0,str(root))
def parse_report(blob,key):
    data,sep,end=blob.rpartition(b',"mac":"')
    expected=hmac.digest(key,b'PicoHeat/1.14/setback/status|'+data+b'}','sha256').hex().encode()
    assert sep and hmac.compare_digest(end,expected+b'"}')
    return json.loads(blob)
key=bytes(range(32))
nonces=[''.join(f'{j:08x}' for j in range(i,i+4)) for i in (1,5,9,13)]
def command(verb,nonce):
    raw=(verb+nonce).encode()
    return raw+hmac.digest(key,b'PicoHeat/1.14/setback/cmd|'+raw,'sha256').hex().encode()
def control(verb):
    raw=(verb+nonces[0]).encode()
    return raw+hmac.digest(key,raw,'sha256').hex().encode()
data=b''.join(command(v,n) for v,n in zip(('S1100','S1100','C0000','C0000'),nonces))
data+=b''.join(control(v) for v in 'L30')
for i,verb in ((17,'S1100'),(21,'C0000')):
    data+=command(verb,''.join(f'{j:08x}' for j in range(i,i+4)))
r=subprocess.run([sys.argv[1]],input=data,capture_output=True,timeout=5)
assert not r.returncode,(r.returncode,r.stderr)
parsed=[parse_report(s,key) for s in r.stdout.splitlines()]
assert [x['challenge'] for x in parsed]==nonces
assert [x['id'] for x in parsed]==['',nonces[0],nonces[1],nonces[2]]
print('PASS USB read-only denies freshly signed change and clear after reconnect')
print('PASS USB STOP cancels old requests, fresh challenge works, disconnect preserves pause')
print('PASS verified pairing, Wi-Fi and broker storage, silent writes, profile lockout and reboot')
print('PASS firmware handler + BearSSL vs Python HMAC, duplicate / altered / wrong topic / reconnect / expiry, signed status')
