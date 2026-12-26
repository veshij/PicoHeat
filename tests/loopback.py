"""Run with amqtt 0.12.x, paho-mqtt 2.x and the history and direct host executables.
Only a temporary broker on the IPv4 loopback interface and in-memory SQLite.
"""
import asyncio,json,logging,queue,socket,subprocess,sys,threading
from pathlib import Path
from amqtt.broker import Broker
import paho.mqtt.client as mqtt
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from history_store import open_archive,ingest,LEGACY_VIEW,require_qos1,receive_batch
from types import SimpleNamespace
from paho.mqtt.reasoncodes import ReasonCode
from paho.mqtt.packettypes import PacketTypes
import tempfile,sqlite3
logging.disable(logging.WARNING)
def exact(stream,n):
    b=b''
    while len(b)<n:
        part=stream(n-len(b))
        if not part:raise EOFError
        b+=part
    return b
def check_qos():
    def reason(q):return ReasonCode(PacketTypes.SUBACK,identifier=q)
    require_qos1([reason(1)])
    for bad in ([],[reason(0)],[reason(128)]):
        try:require_qos1(bad)
        except RuntimeError:pass
        else:raise AssertionError("invalid subscription")
    db=open_archive(':memory:')
    acks=[]
    def on_ack(mid,qos):
        assert not db.in_transaction
        assert db.execute('SELECT count(*) FROM samples').fetchone()==(1,)
        acks.append((mid,qos))
    client=SimpleNamespace(ack=on_ack)
    packet=json.dumps(dict(v=1,boot='0'*16,page=1,samples=[dict(cycle=1,up_s=1,utc=None,r=[0]*15)]))
    msg=SimpleNamespace(topic="test",qos=0,mid=9,payload=packet)
    try:receive_batch(client,db,'device','test',msg)
    except RuntimeError:pass
    else:raise AssertionError("accepted QoS 0")
    assert not acks and db.execute('SELECT count(*) FROM samples').fetchone()==(0,)
    msg.qos=1
    receive_batch(client,db,'device','test',msg)
    assert acks==[(9,1)] and not db.in_transaction
    db.close()
    try:receive_batch(client,db,'device','test',msg)
    except sqlite3.Error:pass
    else:raise AssertionError("database failure not propagated")
    assert acks==[(9,1)]
    print("PASS QoS downgrade rejected, QoS 1 commit before ACK, database failure without ACK")

def check_archive():
    with tempfile.TemporaryDirectory() as folder:
        path=Path(folder)/'fixture.db'
        with sqlite3.connect(path) as db:
            db.execute(LEGACY_VIEW)
        db.close()
        db=open_archive(path)
        regs=[0,0,65535,1264,65436,1,0,0,0,0,1,0,0,0,0]
        entry={'cycle':1,'up_s':10,'utc':None,'r':regs}
        page={'v':1,'boot':'0'*16,'page':1,'samples':[entry]}
        ingest(db,'test',json.dumps(page))
        assert db.execute('SELECT ntc_f,tank_f,mcu_f,dial_f,target_f FROM readings').fetchone()==(-0.1,126.4,-10,None,None)
        db.execute('DROP VIEW readings')
        db.execute(LEGACY_VIEW)
        db.close()
        db=open_archive(path)
        assert db.execute('SELECT ntc_f,mcu_f,dial_f,target_f FROM readings').fetchone()==(-0.1,-10,None,None)
        assert db.execute('SELECT r2,r4,r5,r10 FROM samples').fetchone()==(65535,65436,1,1)
        db.execute('DROP VIEW readings')
        db.execute(LEGACY_VIEW)
        db.execute("""CREATE TRIGGER protect_readings INSTEAD OF DELETE ON Readings
                      BEGIN SELECT RAISE(ABORT, 'protected'); END""")
        db.close()
        db=open_archive(path)
        try:
            db.execute('DELETE FROM readings')
        except sqlite3.IntegrityError as exc:
            assert str(exc)=='protected'
            db.rollback()
        else:
            raise AssertionError('custom trigger lost')
        assert db.execute('SELECT count(*) FROM samples').fetchone()==(1,)
        db.execute('DROP VIEW readings')
        db.execute('CREATE VIEW Readings AS SELECT 42 AS custom')
        db.close()
        db=open_archive(path)
        assert db.execute('SELECT custom FROM readings').fetchone()==(42,)
        db.close()
    print('PASS SQLite migration, signed values, modes, mixed-case view, custom trigger and original samples')

def check_client(port):
    # Only forward bytes. The firmware adapter builds and consumes the MQTT packets.
    with socket.create_connection(('127.0.0.1',port),timeout=4) as sock:
        child=subprocess.Popen([sys.argv[3],'--pipe'],stdin=subprocess.PIPE,stdout=subprocess.PIPE)
        try:
            sent=[]
            while line:=child.stdout.readline():
                op,n=line.split()
                n=int(n)
                if op==b'W':
                    data=exact(child.stdout.read,n)
                    sent.append(data[0])
                    sock.sendall(data)
                else:
                    assert op==b'R' and 0<n<=3
                    data=sock.recv(n)
                    child.stdin.write(bytes([len(data)])+data)
                    child.stdin.flush()
            assert child.wait(timeout=4)==0
            assert sent==[0x10,0x82,0x30,0x32,0xe0],sent
        finally:
            if child.poll() is None:child.kill()
            child.communicate(timeout=4)
    print('PASS full coreMQTT CONNECT, SUBACK, QoS 0 echo, QoS 1 PUBACK and DISCONNECT via loopback')
def check(port):
    check_client(port)
    check_qos()
    check_archive()
    # An interrupted Discovery connection must not close the state stream.
    wire=subprocess.check_output([sys.argv[2],'--wire'])
    assert wire[0]==0x33 and len(wire)>130000
    def connect(name):
        sock=socket.create_connection(('127.0.0.1',port),timeout=5)
        sock.sendall(b'\x10\x10\x00\x04MQTT\x04\x02\x00\x5a\x00\x04'+name)
        assert exact(sock.recv,4)==b'\x20\x02\x00\x00'
        return sock
    with connect(b'live') as main:
        with connect(b'conf') as partial:
            partial.sendall(wire[:62000])
            # QoS 1 state reaches the broker while Discovery is incomplete.
            main.sendall(b'\x32\x1a\x00\x0apico/state\x00\x07'+b'{"cycle":42}')
            assert exact(main.recv,4)==b'\x40\x02\x00\x07'
        with connect(b'conf') as cfg:
            cfg.sendall(wire)
            assert exact(cfg.recv,4)==b'\x40\x02\x00\x01'
            cfg.sendall(b'\xe0\x00')
        main.sendall(b'\xc0\x00')
        assert exact(main.recv,2)==b'\xd0\x00'
        main.sendall(b'\xe0\x00')
    print('PASS separate Discovery interrupted at 62 KB, full retransmission, PUBACK, live session survives')
    db=open_archive(':memory:')
    ready=threading.Event()
    items=queue.Queue()
    viewer=mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,client_id='history-test',manual_ack=True)
    viewer.on_connect=lambda c,u,flags,code,props:c.subscribe('picoheat/simulator/history',1)
    def subscribed(c,u,mid,reasons,props):
        require_qos1(reasons)
        ready.set()
    viewer.on_subscribe=subscribed
    viewer.on_message=lambda c,u,msg:items.put(msg)
    viewer.connect('127.0.0.1',port,30)
    viewer.loop_start()
    assert ready.wait(4)
    try:
        for attempt in range(2):
            with socket.create_connection(('127.0.0.1',port),timeout=4) as client:
                client.sendall(b'\x10\x10\x00\x04MQTT\x04\x02\x00\x14\x00\x04chip')
                assert exact(client.recv,4)==b'\x20\x02\x00\x00'
                sim=subprocess.Popen([sys.argv[1],'--wire'],stdin=subprocess.PIPE,stdout=subprocess.PIPE)
                try:
                    header=exact(sim.stdout.read,3)
                    assert header[0]==0x32 and header[1]&128
                    frame=header+exact(sim.stdout.read,(header[1]&127)+128*header[2])
                    client.sendall(frame)
                    ack=exact(client.recv,4)
                    assert ack==b'\x40\x02\x80\x01'
                    # First disconnect loses the broker ACK. Replay after simulated reset.
                    sim.communicate(input=(ack if attempt else b''),timeout=4)
                    assert sim.returncode==(0 if attempt else 2)
                finally:
                    if sim.poll() is None:sim.kill();sim.wait()
                msg=items.get(timeout=4)
                assert msg.qos==1 and not msg.retain
                receive_batch(viewer,db,'simulator','picoheat/simulator/history',msg)
                assert db.execute('SELECT count(*),min(utc),max(utc),min(target_f) FROM readings').fetchone()==(6,1800000010,1800000060,120)
                client.sendall(b'\xe0\x00')
        data=json.loads(msg.payload)
        data['page']=2
        data['samples'][1]['r']=[]
        try:ingest(db,'simulator',json.dumps(data))
        except ValueError:pass
        else:raise AssertionError('accepted invalid page')
        assert db.execute('SELECT count(*) FROM samples').fetchone()==(6,)
        print('PASS loopback QoS 1, lost ACK, reconnect, ordered timestamps, SQLite duplicate suppression and atomic rollback')
    finally:
        viewer.disconnect();viewer.loop_stop();db.close()
async def main():
    broker=Broker({'listeners':{'default':{'type':'tcp','bind':'127.0.0.1:0'}},
                   'plugins':{'amqtt.plugins.authentication.AnonymousAuthPlugin':{'allow_anonymous':True}}})
    await broker.start()
    try:
        port=broker._servers['default'].instance.sockets[0].getsockname()[1]
        await asyncio.to_thread(check,port)
    finally:await broker.shutdown()
asyncio.run(main())
