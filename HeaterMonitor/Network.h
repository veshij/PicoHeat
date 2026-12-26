#pragma once
#include "Version.h"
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
#include "MqttInput.h"
// A second MQTT client has its own TCP framing and cannot interrupt a
// telemetry packet. It authenticates with the same local broker profile.
class ConfigLink {
    MqttInput<WiFiClient,512> stream;
    PubSubClient client;
    char name[40]={};
    const heat::Config *profile=nullptr;
public:
    ConfigLink():client(stream){}
    void begin(IPAddress ip,const char *id,const heat::Config &c){
        profile=&c;
        snprintf(name,sizeof(name),"dc_%s",id+3);
        client.setServer(ip,c.port);
        client.setKeepAlive(90);
        client.setSocketTimeout(4);
        client.setBufferSize(512);
        stream.setTimeout(1800);
    }
    bool open(){stream.newStream();return client.connect(name,profile->user,profile->pass);}
    bool connected(){return !stream.inputFailed() && stream.connected();}
    int room(){return stream.availableForWrite();}
    size_t write(const uint8_t *p,size_t n){return stream.write(p,n);}
    int available(){return stream.available();}
    int read(){return stream.read();}
    void close(){stream.stop(100);}
};
class Network {
    HA ha;
    MqttInput<WiFiClient,2432> socket;
    PubSubClient mqtt;
    bool joining=false;
    uint32_t lastWiFi=0,lastBroker=0,lastState=0,lastNet=0;
    ConfigLink configLink;
    direct::DiscoveryJob discovery;
    char netTopic[96];
    const char *lastError="none";
    int lastCode=0;
    uint32_t failures=0,joins=0,sessionStart=0;
    bool online=false;
    char id[40],state[85],avail[85];
    IPAddress ip;
    char sbCommand[85],sbStatus[85],command[85],report[85],rawTopic[85];
    heat::RawQueue outbox;
    inline static Network *self=nullptr;
    bool canStart=false;
    uint32_t lastReport=0,lastReplay=0;
    static void onMessage(char *topic,uint8_t *payload,unsigned n){
        if(self)self->dispatch(topic,payload,n);
    }
    void dispatch(const char *topic,const uint8_t *payload,unsigned n){
        if(!strcmp(topic,rawTopic)){
            if(socket.header==0x30)outbox.brokerEcho(payload,n);
        }else if(!strcmp(topic,sbCommand)){
            remote.receive(payload,n,canStart,true);
        }else if(!strcmp(topic,command)){
            remote.receive(payload,n,canStart);
        }else{
            ha.input(topic,payload,n,socket.header,remote,archive.utcMs());
        }
    }
    void resetSession(){
        online=false;
        discovery.reset(configLink);
        ha.reset();
        remote.resetConnection();
    }
    void failed(const char *why){
        ++failures;lastError=why;lastCode=mqtt.state();
        resetSession();
        socket.stop(100);status="MQ?";
    }
    bool diagnostics(uint32_t now){
        char b[550];
        int n=snprintf(b,sizeof(b),
            "{\"fw\":\"" PICOHEAT_VERSION "\",\"attempts\":%u,\"sessions\":%lu,\"uptime_ms\":%lu,"
            "\"connected_ms\":%lu,\"failures\":%lu,\"last_failure\":\"%s\","
            "\"last_mqtt_code\":%d,\"rssi_dbm\":%ld,\"discovery\":\"%s\","
            "\"discovery_attempts\":%lu,\"discovery_failures\":%lu,\"discovery_acks\":%lu,"
            "\"discovery_bytes\":%lu,\"last_discovery_failure\":\"%s\"}",
            attempts,(unsigned long)joins,(unsigned long)now,(unsigned long)(now-sessionStart),
            (unsigned long)failures,lastError,lastCode,(long)WiFi.RSSI(),discovery.state(),
            (unsigned long)discovery.attempts,(unsigned long)discovery.failures,
            (unsigned long)discovery.completed,(unsigned long)discovery.sent,discovery.error);
        lastNet=now;
        return n>0 && size_t(n)<sizeof(b) && mqtt.publish(netTopic,b,false);
    }
public:
    unsigned attempts=0;
    const char *stage="idle";
    void debug(){
        Serial.printf("NET attempts=%u stage=%s mqtt=%d session_len=%u bytes=%lu\n",
            attempts,stage,mqtt.state(),unsigned(strlen(ha.session)),(unsigned long)discovery.sent);
        Serial.printf("NET last=%s code=%d discovery=%s last_discovery=%s\n",lastError,lastCode,discovery.state(),discovery.error);
    }
    history::Archive archive;
    Remote remote;
    const char *status="USB";
    Network(): mqtt(socket){}
    bool configured=false,brokerStored=false;
    void begin(heat::Config &c){
        remote.begin();
        direct::Profile profile{};
        EEPROM.get(direct::Profile::slot,profile);
        brokerStored=profile.valid();
        const bool profileOk=brokerStored && c.ok() && c.ssid[0];
        const bool usable=profileOk && ip.fromString(profile.host) && mqtt.setBufferSize(2432);
        snprintf(id,sizeof(id),"ph_%s_com",rp2040.getChipID());
        const uint32_t hi=get_rand_32(),lo=get_rand_32();
        // Scan once even if networking cannot start. Only USB export is then available.
        archive.begin(id,hi,lo,usable);
        if(!usable){status=brokerStored?"CFG":"USB";return;}
        strcpy(c.host,profile.host);strcpy(c.user,profile.user);strcpy(c.pass,profile.password);
        c.port=1883;
        snprintf(state,sizeof(state),"picoheat/%s/state",id);
        snprintf(avail,sizeof(avail),"picoheat/%s/ha/availability",id);
        ha.begin(id);
        configLink.begin(ip,id,c);
        snprintf(netTopic,sizeof(netTopic),"picoheat/%s/network/status",id);
        snprintf(sbCommand,sizeof(sbCommand),"picoheat/%s/setback/cmd",id);
        snprintf(sbStatus,sizeof(sbStatus),"picoheat/%s/setback/status",id);
        snprintf(command,sizeof(command),"picoheat/%s/test/cmd",id);
        snprintf(report,sizeof(report),"picoheat/%s/test/status",id);
        snprintf(rawTopic,sizeof(rawTopic),"picoheat/%s/raw",id);

        outbox.begin(hi,lo);
        self=this;
        mqtt.setCallback(onMessage);
        mqtt.setServer(ip,c.port);mqtt.setSocketTimeout(4);mqtt.setKeepAlive(30);
        socket.setTimeout(1800);
        status="NET";configured=true;lastBroker=millis()-15000;
    }
    void record(const heat::Diagnostics &d,uint64_t end){
        if(configured)outbox.add(d,end);
    }
    void offline(){
        resetSession();
        if(configured&&mqtt.connected()){
            mqtt.publish(avail,"offline",true);
            mqtt.disconnect();
        }
    }

private:
    bool wifiReady(const heat::Config &c,uint32_t now){
        if(joining && WiFi.status()==WL_CONNECTED)return true;
        if(online)failed("wifi");
        status="NET";
        if(!joining||now-lastWiFi>=30000){
            if(joining){socket.stop(); WiFi.disconnect();}
            joining=true;lastWiFi=now;
            WiFi.beginNoBlock(c.ssid,c.key);
        }
        return false;
    }

    void connectBroker(const heat::Config &c,const heat::LocalPoll &timer,uint32_t now){
        if(online)failed("connection");
        status="MQ?";
        if(now-lastBroker<15000 || !timer.allowHandshake(now))return;
        lastBroker=now;
        ++attempts;stage="connect";
        socket.newStream();
        if(!mqtt.connect(id,c.user,c.pass,avail,1,true,"offline"))return failed("connect");
        online=true;sessionStart=millis();++joins;
        stage="subscribe";
        if(!mqtt.subscribe(command,0) || !mqtt.publish(avail,"offline",true)||!mqtt.subscribe(rawTopic,0)||!ha.start(mqtt,socket)||
           (remote.isPaired() && !mqtt.subscribe(sbCommand,0))){
            return failed("subscribe");
        }
        outbox.reconnect();
        stage="loop";
        archive.link.reconnect();
        discovery.newSession(configLink,sessionStart);
    }

    void receive(const heat::Stats &st,const heat::Reading &r,bool locked,const heat::LocalPoll &timer){
        canStart=!locked;
        ha.permission=(discovery.confirmed && !locked && remote.isPaired() && timer.enabled &&
                       heat::LocalPoll::current(st,millis()) && !remote.running())
                      ?direct::allowed(r,remote.setback,heat::banks.values(heat::Product),heat::banks.values(heat::Settings))
                      :direct::Permissions{};
        socket.beginDispatch();
        if(!mqtt.loop())return failed("loop");
        if(socket.inputFailed())return failed("packet");
        if(socket.suback)ha.acknowledge(socket.suback,socket.granted);
        archive.link.received(archive.log,socket.puback);
        if(ha.replay){discovery.birth(millis());ha.replay=false;}
    }

    void publish(const heat::Stats &st,const heat::Reading &r,const heat::LocalPoll &timer,
                 uint32_t now,bool fresh,bool changed,bool locked){
        stage="telemetry";
        status="MQ";
        const bool valid=heat::LocalPoll::current(st,millis());
        if(fresh||changed||now-lastState>=5000){
            lastState=now;
            static char b[2048];
            if(valid && !heat::payload(b,sizeof(b),st,r))return failed("encode");
            // Retain discovery and availability only. Never replay a sensor value.
            if((valid&&!mqtt.publish(state,b,false))||!mqtt.publish(avail,valid?"online":"offline",true)){
                return failed("state");
            }
        }
        if((fresh||now-lastNet>=10000) && !diagnostics(millis()))return failed("diagnostics");
        if(!outbox.flushOne(mqtt,rawTopic,time_us_64())){
            return failed("raw");
        }
        if(fresh || now-lastReplay>=60000u){heat::banks.replay();lastReplay=now;}
        if(!heat::banks.publishOne(mqtt,id,outbox.bootId(),time_us_64()/1000)){
            return failed("bank");
        }
        const PollStatus poll{timer.enabled,timer.saved,locked,outbox.pending(),outbox.dropped()};
        if(!ha.refresh(mqtt,remote,valid?&r:nullptr,poll,fresh||changed||remote.setback.dirty,archive.utcMs())){
            return failed("ha");
        }
        if(fresh||remote.changed()||(remote.isPaired()&&remote.setback.dirty)||now-lastReport>=3000){
            static char buf[1280];
            remote.describe(buf,sizeof(buf),poll);
            static char result[512];
            if(!remote.isPaired())remote.setback.dirty=false;
            if(remote.isPaired() && (!remote.describeSetback(result,sizeof(result),locked) ||
                                    !mqtt.publish(sbStatus,result,false))){
                return failed("setback_status");
            }
            if(!mqtt.publish(report,buf,false)){
                return failed("report");
            }
            lastReport=now;
        }
        if(!remote.setback.pending && !archive.pump(mqtt,socket,fresh)){
            return failed("history");
        }
    }

    void sendDiscovery(const heat::LocalPoll &timer){
        // Pump one chunk per pass. Only start a potentially blocking handshake
        // with ample time left before the next local poll.
        const uint32_t at=millis();
        bool canOpen=!remote.running() && !remote.setback.pending &&
                     timer.allowHandshake(at);
        const auto before=discovery.completed;
        discovery.step(configLink,at,canOpen,ha.config,id,ha.session);
        if(before!=discovery.completed){
            ha.prev=-1;heat::banks.replay();
            lastState=at-5000;lastNet=at-10000;
        }
    }

public:
    void tick(const heat::Config &c,const heat::Stats &st,const heat::Reading &r,bool changed,bool locked,const heat::LocalPoll &timer){
        if(!configured)return;
        archive.tick();
        const uint32_t now=millis();
        if(!wifiReady(c,now))return;
        if(timer.allowReconnect(now))archive.sync(now);
        const bool fresh=!mqtt.connected();
        if(fresh)connectBroker(c,timer,now);
        if(!online)return;

        receive(st,r,locked,timer);
        if(!online)return;
        publish(st,r,timer,now,fresh,changed,locked);
        if(!online)return;
        sendDiscovery(timer);
        stage="ready";
    }
};
