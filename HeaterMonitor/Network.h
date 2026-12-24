#pragma once
#include <WiFi.h>
#include <PubSubClient.h>
#include "Discovery.h"
#include "Banks.h"
#include "LocalPoll.h"
#include "Remote.h"
#include "RawQueue.h"
#include <pico/time.h>
#include "HA.h"
#include "FlashHistory.h"
class Network {
    HA ha;
    HASocket socket;
    PubSubClient mqtt;
    bool enabled=false,joining=false;
    uint32_t lastWiFi=0,lastBroker=0,lastState=0,lastAnnounce=0;
    char id[40],state[85],avail[85];
    IPAddress ip;
    char sbCommand[85],sbStatus[85],command[85],report[85],rawTopic[85];
    heat::RawQueue outbox;
    inline static Network *self=nullptr;
    bool canStart=false;
    uint32_t lastReport=0,lastReplay=0;
    static void onMessage(char *topic,uint8_t *payload,unsigned n){
        if(self && !strcmp(topic,self->rawTopic)){
            if(self->socket.header==0x30)self->outbox.brokerEcho(payload,n);
            return;
        }
        if(self && !strcmp(topic,self->sbCommand)){
            self->remote.receive(payload,n,self->canStart,true);
            return;
        }
        if(self && !strcmp(topic,self->command))
            self->remote.receive(payload,n,self->canStart);
        else if(self)self->ha.input(topic,payload,n,self->socket.header,self->remote);
    }
    bool announce(bool fresh,uint32_t now){
        if(!fresh && (!ha.replay || now-lastAnnounce<20000))return true;
        stage="discovery";
        socket.sent=0;
        socket.streaming=true;
        bool sent=direct::sendDiscovery(socket,ha.config,id,ha.session);
        socket.streaming=false;
        if(!sent)return false;
        stage="published";
        lastAnnounce=now;ha.replay=false;ha.prev=-1;
        heat::banks.replay();
        return true;
    }
public:
    unsigned attempts=0;
    const char *stage="idle";
    void debug(){
        Serial.printf("NET attempts=%u stage=%s mqtt=%d session_len=%u bytes=%lu\n",
            attempts,stage,mqtt.state(),unsigned(strlen(ha.session)),socket.sent);
    }
    history::Archive archive;
    Remote remote;
    const char *status="USB";
    Network(): mqtt(socket){}
    bool configured=false;
    void begin(heat::Config &c){
        remote.begin();
        direct::Profile profile{};
        EEPROM.get(direct::Profile::slot,profile);
        if(!profile.valid() || !c.ok()){status="USB";return;}
        strcpy(c.host,profile.host);strcpy(c.user,profile.user);strcpy(c.pass,profile.password);
        c.port=1883;configured=true;
        if(!c.ssid[0]||!c.host[0])return;
        if(!ip.fromString(c.host)||!mqtt.setBufferSize(2432)){status="CFG";return;}
        snprintf(id,sizeof(id),"ph_%s_com",rp2040.getChipID());
        snprintf(state,sizeof(state),"picoheat/%s/state",id);
        snprintf(avail,sizeof(avail),"picoheat/%s/ha/availability",id);
        ha.begin(id);
        snprintf(sbCommand,sizeof(sbCommand),"picoheat/%s/setback/cmd",id);
        snprintf(sbStatus,sizeof(sbStatus),"picoheat/%s/setback/status",id);
        snprintf(command,sizeof(command),"picoheat/%s/test/cmd",id);
        snprintf(report,sizeof(report),"picoheat/%s/test/status",id);
        snprintf(rawTopic,sizeof(rawTopic),"picoheat/%s/raw",id);

        const uint32_t hi=get_rand_32(),lo=get_rand_32();
        outbox.begin(hi,lo);
        archive.begin(id,hi,lo);
        self=this;
        mqtt.setCallback(onMessage);
        mqtt.setServer(ip,c.port);mqtt.setSocketTimeout(2);mqtt.setKeepAlive(20);
        socket.setTimeout(1100);
        status="NET";enabled=true;lastBroker=millis()-15000;
    }
    void record(const heat::Diagnostics &d,uint64_t end){
        if(enabled)outbox.add(d,end);
    }
    void offline(){
        remote.resetConnection();
        if(enabled&&mqtt.connected()){
            mqtt.publish(avail,"offline",true);
            mqtt.disconnect();
        }
    }
    void tick(const heat::Config &c,const heat::Stats &st,const heat::Reading &r,bool changed,bool locked,const heat::LocalPoll &timer,bool saved){
        if(!enabled)return;
        archive.tick();
        const uint32_t now=millis();
        if(!joining||WiFi.status()!=WL_CONNECTED){
            remote.resetConnection();status="NET";
            if(!joining||now-lastWiFi>=30000){
                if(joining){socket.stop(); WiFi.disconnect();}
                joining=true;lastWiFi=now;
                WiFi.beginNoBlock(c.ssid,c.key);
            }
            return;
        }
        if(timer.allowReconnect(now))archive.sync(now);
        bool fresh=false;
        if(!mqtt.connected()){
            remote.resetConnection();status="MQ?";
            if(now-lastBroker<15000 || !timer.allowReconnect(now))return;
            lastBroker=now;
            ++attempts;stage="connect";
            if(!mqtt.connect(id,c.user[0]?c.user:nullptr,c.user[0]?c.pass:nullptr,avail,1,true,"offline"))return;
            stage="subscribe";
            if(c.user[0] && c.pass[0] && !mqtt.subscribe(command,0)){
                socket.stop();return;
            }
            if(!mqtt.publish(avail,"offline",true)||!mqtt.subscribe(rawTopic,0)||!ha.start(mqtt)||
               (remote.isPaired() && !mqtt.subscribe(sbCommand,0))){
                socket.stop();return;
            }
            outbox.reconnect();
            stage="loop";
            archive.link.reconnect();
            fresh=true;
        }
        canStart=!locked;
        ha.permission=(!locked && remote.isPaired() && timer.enabled && st.valid &&
                       heat::LocalPoll::fresh(millis(),st.last) && !remote.running())
                      ?direct::allowed(r,remote.setback,heat::banks.values(heat::Product),heat::banks.values(heat::Settings))
                      :direct::Permissions{};
        socket.header=-1;
        socket.puback.reset();
        if(!mqtt.loop()){remote.resetConnection();status="MQ?";return;}
        archive.link.received(archive.log,socket.puback.id());
        if(!announce(fresh,now)){socket.stop();remote.resetConnection();status="MQ?";return;}
        stage="telemetry";
        status="MQ";
        if(!outbox.flushOne(mqtt,rawTopic,time_us_64(),true)){
            socket.stop();remote.resetConnection();status="MQ?";return;
        }
        if(fresh || now-lastReplay>=60000u){heat::banks.replay();lastReplay=now;}
        if(!heat::banks.publishOne(mqtt,id,outbox.bootId(),time_us_64()/1000)){
            socket.stop();remote.resetConnection();status="MQ?";return;
        }
        if(!ha.refresh(mqtt,remote,r,timer.enabled,saved,locked,outbox.pending(),outbox.dropped(),fresh||changed||remote.setback.dirty)){
            socket.stop();remote.resetConnection();status="MQ?";return;
        }
        if(fresh||remote.changed()||(remote.isPaired()&&remote.setback.dirty)||now-lastReport>=3000){
            static char buf[1280];
            remote.describe(buf,sizeof(buf),locked,timer.enabled,saved,outbox.pending(),outbox.dropped());
            static char result[512];
            if(!remote.isPaired())remote.setback.dirty=false;
            if(remote.isPaired() && (!remote.describeSetback(result,sizeof(result),locked) ||
                                    !mqtt.publish(sbStatus,result,false))){
                socket.stop();remote.resetConnection();status="MQ?";return;
            }
            if(!mqtt.publish(report,buf,false)){
                socket.stop();remote.resetConnection();status="MQ?";return;
            }
            lastReport=now;
        }
        if(fresh||changed||now-lastState>=5000){
            lastState=now;
            static char b[2048];
            bool valid=heat::LocalPoll::fresh(millis(),st.last) && heat::payload(b,sizeof(b),st,r)>0;
            // Retain discovery and availability only. Never replay a sensor value.
            if((valid&&!mqtt.publish(state,b,false))||!mqtt.publish(avail,valid?"online":"offline",true)){
                socket.stop();remote.resetConnection();status="MQ?";return;
            }
        }
        if(!remote.setback.pending && !archive.pump(mqtt,socket,fresh)){
            socket.stop();remote.resetConnection();status="MQ?";
            return;
        }
        stage="ready";
    }
};
