#pragma once
#include "Version.h"
#include <WiFi.h>
#include "Broker.h"
#include "Telemetry.h"
#include "Banks.h"
#include "LocalPoll.h"
#include "Remote.h"
#include "RawQueue.h"
#include <pico/time.h>
#include "HA.h"
#include "DiscoveryStream.h"
#include "FlashHistory.h"
// A second MQTT client has its own TCP framing and cannot interrupt a
// telemetry packet. It authenticates with the same local broker profile.
class ConfigLink {
    uint8_t input[512];
    Broker<WiFiClient> client{input};
    IPAddress host;
    char name[40]={};
    const direct::Profile *profile=nullptr;
public:
    void begin(IPAddress ip,const char *id,const direct::Profile &c){
        profile=&c;host=ip;
        snprintf(name,sizeof(name),"dc_%s",id+3);
    }
    bool open(){return client.connect(host,direct::mqttPort,name,profile->user,profile->password);}
    WiFiClient &stream(){return client.tcp;}
    void close(){client.stop();}
};
class Network {
    HA ha;
    heat::Payload body;
    uint8_t input[2432];
    Broker<WiFiClient> mqtt{input};
    bool joining=false;
    uint32_t lastWiFi=0,lastBroker=0,lastNet=0;
    ConfigLink configLink;
    direct::DiscoveryJob discovery;
    char netTopic[96];
    const char *lastError="none";
    int lastCode=0;
    uint32_t failures=0,joins=0,sessionStart=0;
    bool online=false;
    char id[40],state[85],avail[85];
    IPAddress ip;
    direct::Profile profile{};
    char sbCommand[85],sbStatus[85],command[85],report[85],rawTopic[85];
    heat::RawQueue outbox;
    MqttSubscription rawSub,testSub,setbackSub;
    bool canStart=false;
    uint32_t lastReport=0,lastReplay=0;
    static void onMessage(void *context,const char *topic,const uint8_t *payload,unsigned n,int header){
        static_cast<Network*>(context)->dispatch(topic,payload,n,header);
    }
    void dispatch(const char *topic,const uint8_t *payload,unsigned n,int header){
        if(!strcmp(topic,rawTopic)){
            if(header==0x30)outbox.brokerEcho(payload,n);
        }else if(!strcmp(topic,sbCommand)){
            if(setbackSub.granted)remote.receive(payload,n,canStart,true);
        }else if(!strcmp(topic,command)){
            if(testSub.granted)remote.receive(payload,n,canStart);
        }else{
            ha.input(topic,payload,n,header,remote,archive.utcMs());
        }
    }
    void resetSession(){
        online=false;stage="offline";
        archive.link.disconnected(millis());
        discovery.reset(configLink);
        ha.reset();
        rawSub={};testSub={};setbackSub={};
        remote.resetConnection();
    }
    void failed(const char *why){
        ++failures;lastError=why;lastCode=mqtt.state();
        resetSession();
        mqtt.stop();status="MQ?";
    }
    bool diagnostics(uint32_t now){
        int n=snprintf(body,sizeof(body),
            "{\"fw\":\"" PICOHEAT_VERSION "\",\"attempts\":%u,\"sessions\":%lu,\"uptime_ms\":%lu,"
            "\"connected_ms\":%lu,\"failures\":%lu,\"last_failure\":\"%s\","
            "\"raw_subscription\":\"%s\",\"test_subscription\":\"%s\",\"setback_subscription\":\"%s\",\"last_mqtt_code\":%d,\"rssi_dbm\":%ld,\"discovery\":\"%s\","
            "\"discovery_attempts\":%lu,\"discovery_failures\":%lu,\"discovery_acks\":%lu,"
            "\"discovery_bytes\":%lu,\"last_discovery_failure\":\"%s\"}",
            attempts,(unsigned long)joins,(unsigned long)now,(unsigned long)(now-sessionStart),
            (unsigned long)failures,lastError,rawSub.state(),testSub.state(),remote.isPaired()?setbackSub.state():"unpaired",lastCode,(long)WiFi.RSSI(),discovery.state(),
            (unsigned long)discovery.attempts,(unsigned long)discovery.failures,
            (unsigned long)discovery.completed,(unsigned long)discovery.sent,discovery.error);
        lastNet=now;
        return n>0 && size_t(n)<sizeof(body) && mqtt.publish(netTopic,body,false);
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
    bool configured=false,brokerStored=false;
    const char *brokerHost()const{return configured?profile.host:brokerStored?"stored":"unset";}
    void begin(const heat::Config &c){
        remote.begin();
        EEPROM.get(direct::Profile::slot,profile);
        brokerStored=profile.valid();
        const bool profileOk=brokerStored && c.ok() && c.ssid[0];
        const bool usable=profileOk && ip.fromString(profile.host);
        snprintf(id,sizeof(id),"ph_%s_com",rp2040.getChipID());
        const uint32_t hi=get_rand_32(),lo=get_rand_32();
        // Scan once even if networking cannot start. Only USB export is then available.
        archive.begin(id,hi,lo,usable);
        if(!usable){status=brokerStored?"CFG":"USB";return;}
        snprintf(state,sizeof(state),"picoheat/%s/state",id);
        snprintf(avail,sizeof(avail),"picoheat/%s/ha/availability",id);
        ha.begin(id);
        configLink.begin(ip,id,profile);
        snprintf(netTopic,sizeof(netTopic),"picoheat/%s/network/status",id);
        snprintf(sbCommand,sizeof(sbCommand),"picoheat/%s/setback/cmd",id);
        snprintf(sbStatus,sizeof(sbStatus),"picoheat/%s/setback/status",id);
        snprintf(command,sizeof(command),"picoheat/%s/test/cmd",id);
        snprintf(report,sizeof(report),"picoheat/%s/test/status",id);
        snprintf(rawTopic,sizeof(rawTopic),"picoheat/%s/raw",id);

        outbox.begin(hi,lo);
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
        status="NET";stage="wifi";
        if(!joining||now-lastWiFi>=30000){
            if(joining){mqtt.stop(); WiFi.disconnect();}
            joining=true;lastWiFi=now;
            WiFi.beginNoBlock(c.ssid,c.key);
        }
        return false;
    }

    void connectBroker(const heat::LocalPoll &timer,uint32_t now){
        if(online)failed("connection");
        status="MQ?";stage="reconnect";
        if(now-lastBroker<15000 || !timer.allowHandshake(now))return;
        lastBroker=now;
        ++attempts;stage="connect";
        if(!mqtt.connect(ip,direct::mqttPort,id,profile.user,profile.password,avail,onMessage,this))return failed("connect");
        online=true;sessionStart=millis();++joins;
        stage="subscribe";
        if(!testSub.start(mqtt,command) || !mqtt.publish(avail,"offline",true)||!rawSub.start(mqtt,rawTopic)||!ha.start(mqtt)||
           (remote.isPaired() && !setbackSub.start(mqtt,sbCommand))){
            return failed("subscribe");
        }
        outbox.reconnect();
        stage="loop";
        discovery.newSession(configLink,sessionStart);
    }

    void receive(const heat::Stats &st,const heat::Reading &r,bool locked,const heat::LocalPoll &timer){
        canStart=!locked;
        ha.permission=(discovery.confirmed && !locked && remote.canSetback() &&
                       timer.enabled && heat::LocalPoll::current(st,millis()))
                      ?direct::allowed(r,remote.setback,heat::banks.values(heat::Product),heat::banks.values(heat::Settings))
                      :direct::Permissions{};
        if(!mqtt.loop())return failed("loop");
        if(mqtt.suback){
            rawSub.acknowledge(mqtt.suback,mqtt.granted);
            ha.acknowledge(mqtt.suback,mqtt.granted);
            if(testSub.acknowledge(mqtt.suback,mqtt.granted) ||
               setbackSub.acknowledge(mqtt.suback,mqtt.granted)){
                remote.requestReport();
                lastNet=millis()-10000;
            }
        }
        archive.link.received(archive.log,mqtt.puback);
        if(ha.replay){discovery.birth(millis());ha.replay=false;}
    }

    void publish(const heat::Stats &st,const heat::Reading &r,const heat::LocalPoll &timer,
                 uint32_t now,bool fresh,bool changed,bool locked){
        stage="telemetry";
        status="MQ";
        const bool valid=heat::LocalPoll::current(st,millis());
        // One publication per sample, plus the current sample on a new connection.
        if(fresh||changed){
            if(valid && !heat::payload(body,sizeof(body),st,r))return failed("encode");
            // Retain discovery and availability only. Keep live samples non-retained.
            if((valid&&!mqtt.publish(state,body,false))||!mqtt.publish(avail,valid?"online":"offline",true)){
                return failed("state");
            }
        }
        if((fresh||now-lastNet>=10000) && !diagnostics(millis()))return failed("diagnostics");
        if(!outbox.flushOne(mqtt,rawTopic,time_us_64())){
            return failed("raw");
        }
        if(fresh || now-lastReplay>=60000u){heat::banks.replay();lastReplay=now;}
        if(!heat::banks.publishOne(mqtt,body,id,outbox.bootId(),time_us_64()/1000)){
            return failed("bank");
        }
        const PollStatus poll{timer.enabled,timer.saved,locked,outbox.pending(),outbox.dropped(),testSub.granted};
        if(!ha.refresh(mqtt,body,remote,valid?&r:nullptr,poll,fresh||changed,archive.utcMs())){
            return failed("ha");
        }
        if(fresh||remote.changed()||(remote.isPaired()&&remote.setback.dirty)||now-lastReport>=3000){
            // describe refreshes the challenge shared by both reports.
            if(!remote.describe(body,sizeof(body),poll))return failed("report");
            static char result[512];
            if(!remote.isPaired())remote.setback.dirty=false;
            if(remote.isPaired() && (!remote.describeSetback(result,sizeof(result),locked || !setbackSub.granted) ||
                                    !mqtt.publish(sbStatus,result,false))){
                return failed("setback_status");
            }
            if(!mqtt.publish(report,body,false)){
                return failed("report");
            }
            lastReport=now;
        }
        if(!remote.setback.pending && !archive.pump(mqtt,body,fresh)){
            return failed("history");
        }
    }

    void sendDiscovery(const heat::LocalPoll &timer){
        // Pump one chunk per pass. Only start a potentially blocking handshake
        // with ample time left before the next local poll.
        const uint32_t at=millis();
        const bool canOpen=!mqtt.inputPending() && !remote.running() &&
                           !remote.setback.pending && timer.allowHandshake(at);
        const auto before=discovery.completed;
        discovery.step(configLink,at,canOpen,ha.config,id,ha.session);
        if(before!=discovery.completed){
            ha.prev=-1;heat::banks.replay();
            lastNet=at-10000;
        }
    }

public:
    void tick(const heat::Config &c,const heat::Stats &st,const heat::Reading &r,bool changed,bool locked,const heat::LocalPoll &timer){
        if(!configured)return;
        archive.tick();
        const uint32_t now=millis();
        if(!wifiReady(c,now))return;
        if(timer.allowReconnect(now))archive.sync(now);
        const bool fresh=!online||!mqtt.connected();
        if(fresh)connectBroker(timer,millis());
        if(!online)return;

        receive(st,r,locked,timer);
        if(!online)return;
        publish(st,r,timer,millis(),fresh,changed,locked);
        if(!online)return;
        sendDiscovery(timer);
        stage="ready";
    }
};
