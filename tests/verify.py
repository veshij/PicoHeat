"""Pass the directory containing the host test executables."""
import hashlib
import subprocess as sp,sys,struct,json,re
from pathlib import Path
from collections import Counter
folder=Path(sys.argv[1]).resolve()
root=Path(__file__).resolve().parents[1]
def exe(name):
    return str(folder/(name+'.exe'))
def crc(data):
    v=65535
    for x in data:
        v^=x
        for _ in range(8):
            v=v>>1 ^ (0xa001 if v&1 else 0)
    return v
record=struct.pack('<I33s65s64s65s97sHBB',0x484d4302,b'Test lan',b'example',b'192.0.2.1',b'pico',b'hello',1883,0,0)
request=(record+struct.pack('<Hxx',crc(record))).hex().encode()
rows=[json.loads(row) for row in sp.check_output([exe('check'),'--frames'],input=request).splitlines()]
assert len(rows)==4
a=rows[:2]
assert a[-1]['cycle']==99
for frame,base,count in zip(rows[2:],(0,8),(8,7)):
    rx=frame['rx']
    packet=bytes.fromhex(rx['hex'])
    assert (rx['cycle'],rx['base'],rx['words'])==(99,base,count)
    assert packet[:3]==bytes([127,4,count*2]) and len(packet)==5+2*count and not crc(packet)
print('PASS raw export includes both CRC-checked replies for the same sample')
print('PASS: base protocol, CRC, display, scheduler, Pause across profile repair and silent flash failures, failed enable -> STOP -> reboot, USB config, raw queue')
sp.check_call([exe('history')])
sp.check_call([exe('setback')])
sp.check_call([exe('reader')])
sp.check_call([exe('availability')])
print('PASS: Setback change and cancellation after restart, limits and readback')
sp.check_call([sys.executable,'-B',str(root/'tests/check_remote.py'),exe('remote')])
regs={}
for raw in sp.check_output([exe('banks')]).splitlines():
    path,data=raw.decode().split(' ',1)
    msg=json.loads(data)
    assert msg['ok'] and msg['fw']=='1.14.7'
    regs[path.split('/bank/')[1]]=msg
assert len(regs)==11 and sum(len(obj['words']) for obj in regs.values())==193
print('PASS: all 11 extended snapshots, 193 registers')
expected=json.loads((root/'entities.json').read_text(encoding='utf8').replace('SESSION_TOKEN','00112233445566778899aabbccddeeff'))
for section in ('device','origin'):
    expected[section]['sw_version']='1.14.7'
wire=sp.check_output([exe('direct')])
config=json.loads(wire)
entity=config['components']
state_topic='picoheat/'+config['device']['identifiers'][0]+'/state'
fields=[c['value_template'].split("'")[1] for c in entity.values() if c.get('state_topic')==state_topic]
assert len(fields)==55 and all(set(sample)==set(fields) for sample in a)
assert a[0]['dial'] is None and a[0]['target'] is None and a[0]['mcu']==-1.3
print('PASS all 55 live fields including cycle against device Discovery')
assert config==expected and len(entity)==297
# Independently pinned to the public registry at eb285f5. Review migrations
# before changing this fingerprint, even when the schema was regenerated.
identity=sorted((c['platform'],c['unique_id'],c['default_entity_id']) for c in entity.values())
digest=hashlib.sha256(json.dumps(identity,separators=(',',':')).encode()).hexdigest()
assert digest=='75e3e8c2424832e7dfd8060828c0bcbab2a05a76b35234b8284064c3aafd91b4', (
    'Home Assistant entity IDs changed',digest)
assert Counter(o['platform'] for o in entity.values())==dict(number=1,button=1,sensor=275,binary_sensor=20)
assert b'SESSION_TOKEN' not in wire and b'/ha/bank/' not in wire and b'@' not in wire
status=[c for c in entity.values() if c.get('state_topic','').endswith('/ha/status')]
assert len(status)==13
assert all(c['expire_after']==35 and not {'availability','availability_topic'} & c.keys() for c in status)
print('PASS 13 HA status entities expire independently of the bench reader')
for uid,c in entity.items():
    assert c['unique_id']==uid
    if c.get('command_topic'):
        assert '/00112233445566778899aabbccddeeff/' in c['command_topic']
        assert not c['retain'] and not c['qos']
        part='setback' if c['platform']=='number' else 'clear'
        prefix='picoheat/'+config['device']['identifiers'][0]+'/ha/'
        assert c['availability_mode']=='all'
        assert {item['topic'] for item in c['availability']}=={prefix+'availability',prefix+part+'/ready'}
        assert c['command_topic']==prefix+'00112233445566778899aabbccddeeff/'+part+'/set'
    t=c.get('state_topic','')
    if '/bank/' in t:
        bank=regs[t.split('/bank/')[1]]
        expr=c['value_template'].split('value_json.',1)[1].split(')')[0].split(' |')[0]
        if expr.startswith('words['):
            offset=int(re.search(r'\d+',expr)[0])
            assert 0<=offset<len(bank['words'])
            assert uid.endswith('_b%d_r%d'%(bank['bank'],offset+bank['base']))
        else:
            item=bank
            for k in expr.split('.'):item=item[k]
print('PASS: MQTT wire length, interrupted writes, echo matching, session freshness, replay, invalid range, retained/duplicate flags')
print('PASS: 297 stable HA entity IDs, every bank template, 2 commands, %d bytes of Discovery'%len(wire))
