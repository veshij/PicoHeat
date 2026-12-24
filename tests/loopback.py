"""Run with amqtt 0.12.x, paho-mqtt 2.x and the path to the history host test.
Only a temporary broker on the IPv4 loopback interface and in-memory SQLite.
"""
import asyncio,json,logging,queue,socket,subprocess,sys,threading
from pathlib import Path
from amqtt.broker import Broker
import paho.mqtt.client as mqtt
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from history_store import open_archive,ingest
logging.disable(logging.WARNING)
def exact(stream,n):
    b=b''
    while len(b)<n:
        part=stream(n-len(b))
        if not part:raise EOFError
        b+=part
    return b
def check(port):
    db=open_archive(':memory:')
    ready=threading.Event()
    items=queue.Queue()
    viewer=mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,client_id='history-test',manual_ack=True)
    viewer.on_connect=lambda c,u,flags,code,props:c.subscribe('picoheat/simulator/history',1)
    viewer.on_subscribe=lambda *args:ready.set()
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
                ingest(db,'simulator',msg.payload)
                viewer.ack(msg.mid,msg.qos)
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
