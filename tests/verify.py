"""Pass the directory containing the seven host-network-free test executables."""
import subprocess as sp,sys,struct,json,re
from pathlib import Path
from collections import Counter
folder=Path(sys.argv[1]).resolve()
root=Path(__file__).resolve().parents[1]
def exe(name):
    return str(folder/(name+'113ha.exe'))
def crc(data):
    v=65535
    for x in data:
        v^=x
        for _ in range(8):
            v=v>>1 ^ (0xa001 if v&1 else 0)
    return v
record=struct.pack('<I33s65s64s65s97sHBB',0x484d4302,b'Test lan',b'example',b'192.0.2.1',b'pico',b'hello',1883,0,0)
request=(record+struct.pack('<Hxx',crc(record))).hex().encode()
a=[json.loads(row) for row in sp.check_output([exe('check')],input=request).splitlines()]
assert len(a)==56 and a[-1]['cycle']==99
print('PASS: base protocol, CRC, display, scheduler, USB config, raw queue, 54 base fields')
sp.check_call([exe('history')])
sp.check_call([exe('setback')])
sp.check_call([exe('availability')])
print('PASS: Setback change and cancellation after restart, limits and readback')
sp.check_call([sys.executable,'-B',str(root/'tests/check_remote.py'),exe('remote')])
regs={}
for raw in sp.check_output([exe('banks')]).splitlines():
    path,data=raw.decode().split(' ',1)
    msg=json.loads(data)
    assert msg['ok'] and msg['fw']=='1.13'
    regs[path.split('/bank/')[1]]=msg
assert len(regs)==11 and sum(len(obj['words']) for obj in regs.values())==193
print('PASS: all 11 extended snapshots, 193 registers')
expected=json.loads((root/'entities.json').read_text(encoding='utf8'))
wire=sp.check_output([exe('direct')])
config=json.loads(wire)
entity=config['components']
assert set(entity)==set(expected['components']) and len(entity)==297
assert config['device']['identifiers']==expected['device']['identifiers']
assert config['device']['sw_version']=='1.13'
assert Counter(o['platform'] for o in entity.values())==dict(number=1,button=1,sensor=275,binary_sensor=20)
assert b'SESSION_TOKEN' not in wire and b'/ha/bank/' not in wire and b'@' not in wire
for uid,c in entity.items():
    assert c['unique_id']==uid and c['default_entity_id']==expected['components'][uid]['default_entity_id']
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
