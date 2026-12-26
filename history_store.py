"""Optional MQTT 3.1.1 history receiver. Python 3.10+, paho-mqtt 2.x.
No control topics or HA database access. Run only when deploying the build.
"""
import argparse
import getpass
import json
import os
import re
import sqlite3
import sys

LEGACY_VIEW="""CREATE VIEW readings AS
        SELECT device,boot,page,slot,cycle,up_s,utc,datetime(utc,'unixepoch') AS measured_utc,
               r2/10.0 AS ntc_f,r3/10.0 AS tank_f,r4/10.0 AS mcu_f,
               r5/10.0 AS dial_f,CASE WHEN r10>1 THEN r10/10.0 END AS target_f,
               (r6 & 63)!=0 AS heat_request,r7 AS faults
        FROM samples"""

def open_archive(path):
    db=sqlite3.connect(path)
    db.execute("PRAGMA journal_mode=WAL")
    db.execute("PRAGMA synchronous=FULL")
    cols=", ".join(f"r{k} INTEGER NOT NULL" for k in range(15))
    db.execute(f"""CREATE TABLE IF NOT EXISTS samples(
        device TEXT NOT NULL, boot TEXT NOT NULL, page INTEGER NOT NULL, slot INTEGER NOT NULL,
        cycle INTEGER NOT NULL, up_s INTEGER NOT NULL, utc INTEGER, {cols},
        PRIMARY KEY(device,boot,page,slot)) WITHOUT ROWID""")
    db.execute("CREATE INDEX IF NOT EXISTS sample_time ON samples(device,utc)")
    # Replace only the original bundled view. Preserve custom views and raw samples.
    view="""CREATE VIEW readings AS
        SELECT device,boot,page,slot,cycle,up_s,utc,datetime(utc,'unixepoch') AS measured_utc,
               (CASE WHEN r2>=32768 THEN r2-65536 ELSE r2 END)/10.0 AS ntc_f,
               r3/10.0 AS tank_f,
               (CASE WHEN r4>=32768 THEN r4-65536 ELSE r4 END)/10.0 AS mcu_f,
               CASE WHEN r5 BETWEEN 100 AND 2000 THEN r5/10.0 END AS dial_f,
               CASE WHEN r10 BETWEEN 100 AND 2000 THEN r10/10.0 END AS target_f,
               (r6 & 63)!=0 AS heat_request,r7 AS faults
        FROM samples"""
    # Check and migrate under the same write lock. Dropping a view also
    # drops its INSTEAD OF triggers, so leave such views under user control.
    with db:
        db.execute("BEGIN IMMEDIATE")
        existing=db.execute("""SELECT sql FROM sqlite_master
            WHERE type IN ('table','view') AND name='readings' COLLATE NOCASE""").fetchone()
        if not existing:
            db.execute(view)
        elif " ".join(existing[0].split())==" ".join(LEGACY_VIEW.split()):
            trigger=db.execute("""SELECT 1 FROM sqlite_master
                WHERE type='trigger' AND tbl_name='readings' COLLATE NOCASE""").fetchone()
            if not trigger:
                db.execute("DROP VIEW readings")
                db.execute(view)
    return db

def uint(v,limit=0xffffffff):
    if type(v) is not int or not 0<=v<=limit:
        raise ValueError("invalid unsigned integer")
    return v

def ingest(db,device,payload):
    if len(payload)>2048:
        raise ValueError("oversize history packet")
    batch=json.loads(payload)
    if not isinstance(batch,dict) or batch.get("v")!=1 or not re.fullmatch("[0-9a-f]{16}",batch["boot"]):
        raise ValueError("invalid history header")
    page=uint(batch["page"])
    rows=batch["samples"]
    if not page or not isinstance(rows,list) or not 1<=len(rows)<=6:
        raise ValueError("invalid batch")
    with db:
        for i,row in enumerate(rows):
            regs=row["r"]
            if not isinstance(regs,list) or len(regs)!=15:
                raise ValueError("invalid bank 0")
            utc=row["utc"]
            if utc is not None:
                uint(utc,0x1ffffffff)
            values=(device,batch["boot"],page,i,uint(row["cycle"]),uint(row["up_s"]),
                    utc,*(uint(r,65535) for r in regs))
            db.execute("INSERT INTO samples VALUES("+",".join("?"*len(values))+") "
                       "ON CONFLICT(device,boot,page,slot) DO UPDATE SET utc=excluded.utc "
                       "WHERE samples.utc IS NULL AND excluded.utc IS NOT NULL",values)

def require_qos1(reasons):
    if len(reasons)!=1 or reasons[0].is_failure or reasons[0].value!=1:
        raise RuntimeError("History needs a QoS 1 subscription. Check broker permissions.")

def receive_batch(client,db,device,topic,msg):
    if msg.topic!=topic:
        return
    if msg.qos!=1:
        raise RuntimeError("History delivery requires QoS 1. Check the publisher and broker.")
    try:
        ingest(db,device,msg.payload)
    except (ValueError,KeyError,TypeError,RecursionError) as exc:
        print(f"Rejected invalid batch: {exc}",file=sys.stderr)
    # SQLite exceptions propagate without acknowledging a failed commit.
    client.ack(msg.mid,msg.qos)

def main():
    import paho.mqtt.client as mqtt
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host",required=True)
    parser.add_argument("--user",required=True)
    parser.add_argument("--device",required=True,help="ph_<chip id>_com")
    parser.add_argument("--db",required=True)
    args=parser.parse_args()
    if not re.fullmatch(r"ph_[A-Za-z0-9]{1,32}_com",args.device):
        parser.error("invalid PicoHeat device id")
    topic=f"picoheat/{args.device}/history"
    db=open_archive(args.db)
    client=mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,client_id="history_"+args.device,
                       protocol=mqtt.MQTTv311,clean_session=False,manual_ack=True)
    client.username_pw_set(args.user,os.environ.get("PICOHEAT_HISTORY_PASSWORD") or getpass.getpass())
    def connected(c,userdata,flags,code,props):
        if code.is_failure:
            raise RuntimeError(f"MQTT connection refused: {code}")
        c.subscribe(topic,qos=1)
    def subscribed(c,userdata,mid,reasons,props):
        require_qos1(reasons)
        print(f"Subscribed to {topic} ({reasons[0]})",flush=True)
    def received(c,userdata,msg):
        receive_batch(c,db,args.device,topic,msg)
    client.on_connect=connected
    client.on_subscribe=subscribed
    client.on_message=received
    try:
        client.connect(args.host,1883,30)
        client.loop_forever()
    finally:
        client.disconnect()
        db.close()

if __name__=="__main__":
    main()
