#pragma once
#include "Direct.h"
#include "DiscoveryStream.h"
#include "Remote.h"
#include "HistoryLink.h"

// PubSubClient 2.8 reads the first fixed-header octet through Client::read().
// Expose that octet for the currently dispatched packet only, fail closed otherwise.
class HASocket:public WiFiClient {
public:
    using WiFiClient::read;
    using WiFiClient::write;
    unsigned long sent=0;
    bool streaming=false;
    size_t write(const uint8_t *data,size_t n) override {
        if(!streaming)return WiFiClient::write(data,n);
        const uint32_t start=millis();
        while(availableForWrite()<int(n) && millis()-start<1000u && connected())delay(1);
        size_t wrote=WiFiClient::write(data,n);
        sent+=wrote;
        return wrote;
    }
    int header=-1;
    history::AckTap puback;
    int read() override {
        int v=WiFiClient::read();
        puback.observe(v);
        if(header<0 && v>=0)header=v;
        return v;
    }
};
struct HA {
    direct::Gate gate;
    direct::Permissions permission{};
    char session[33]={},config[110]={},set[125]={},clear[125]={},ping[112]={},base[80]={};
    char setAv[100]={},clearAv[100]={},number[100]={},status[100]={};
    char latest[33]={};
    uint32_t lastPing=0,lastDisplay=0;
    int prev=-1;
    bool replay=false;
    void reset(){
        permission={};gate={};prev=-1;replay=false;
    }
    void begin(const char *id){
        snprintf(config,sizeof(config),"homeassistant/device/%s/config",id);
        snprintf(base,sizeof(base),"picoheat/%s/ha",id);
        snprintf(setAv,sizeof(setAv),"%s/setback/ready",base);
        snprintf(clearAv,sizeof(clearAv),"%s/clear/ready",base);
        snprintf(number,sizeof(number),"%s/setback/state",base);
        snprintf(status,sizeof(status),"%s/status",base);
    }
    bool start(PubSubClient &client){
        reset();
        for(unsigned j=0;j<4;j++)snprintf(session+8*j,9,"%08lx",(unsigned long)get_rand_32());
        snprintf(set,sizeof(set),"%s/%s/setback/set",base,session);
        snprintf(clear,sizeof(clear),"%s/%s/clear/set",base,session);
        snprintf(ping,sizeof(ping),"%s/%s/ping",base,session);
        lastPing=millis()-5000;
        return client.subscribe(set,0)&&client.subscribe(clear,0)&&client.subscribe(ping,0)&&
               client.subscribe("homeassistant/status",0);
    }
    void input(const char *topic,const uint8_t *p,unsigned n,int header,Remote &remote){
        uint32_t now=millis();
        if(!strcmp(topic,"homeassistant/status")){
            if(header==0x30 && n==6 && !memcmp(p,"online",6))replay=true;
            return;
        }
        if(!strcmp(topic,ping)){
            if(header==0x30)gate.echo(p,n,now);
            return;
        }
        bool release=!strcmp(topic,clear);
        if(!release && strcmp(topic,set))return;
        if(!remote.isPaired()||remote.running()||remote.setback.pending)return;
        unsigned value=gate.accept(p,n,release,header,now,permission);
        prev=-1;
        if(!value)return;
        for(unsigned i=0;i<4;i++)snprintf(latest+8*i,9,"%08lx",(unsigned long)get_rand_32());
        // Native HA commands are broker-authorized in the USB-enrolled bench profile.
        // Signed CLI topics remain independent. Both use the same on-device checks.
        remote.setback.receive(value,latest,now,true);
        permission={};
    }
    bool refresh(PubSubClient &client,Remote &remote,const heat::Reading &r,
                 bool active,bool saved,bool locked,unsigned queued,uint32_t dropped,bool force){
        uint32_t now=millis();
        if(now-lastPing>=1500){
            gate.challenge(now,get_rand_32(),get_rand_32());
            if(!client.publish(ping,gate.token,false))return false;
            lastPing=now;
        }
        const auto &s=remote.setback;
        bool enabled=gate.ready(now)&&!remote.running()&&!locked;
        int flags=(enabled&&permission.set?1:0)|(enabled&&permission.clear?2:0);
        if(!force && flags==prev && now-lastDisplay<3000)return true;
        const auto &d=heat::diag;
        char owned[20]="null",rb[20]="null",num[16];
        if(s.confirmed && s.confirmed==r.regs[10])snprintf(owned,sizeof(owned),"%.1f",s.confirmed/10.0);
        if(s.readback>0 && s.readback!=heat::sb::Clear)snprintf(rb,sizeof(rb),"%.1f",s.readback/10.0);
        const char *response=!latest[0]?"Idle":strcmp(latest,s.ticket)?"See Pico status":s.result;
        static char json[650];
        int k=snprintf(json,sizeof(json),
            "{\"auto\":\"%s\",\"boot_auto\":\"%s\",\"queued\":%u,\"dropped\":%lu,"
            "\"mode\":\"%s\",\"rx\":\"%s\",\"first_us\":%d,\"window_us\":%u,\"bytes\":%u,"
            "\"sb_result\":\"%s\",\"sb_owned\":%s,\"sb_readback\":%s,\"sb_request\":\"%s\"}",
            active?"ON":"OFF",saved?"ON":"OFF",queued,(unsigned long)dropped,
            locked?"locked":!remote.isPaired()?"unpaired":remote.running()?"running":active?"ready":"paused",
            d.result,d.firstUs,d.durationUs,d.total,s.result,owned,rb,response);
        if(k<0||size_t(k)>=sizeof(json)||!client.publish(status,json,false))return false;
        if(r.target>=550 && r.target<=1550){
            snprintf(num,sizeof(num),"%.1f",r.target/10.0);
            if(!client.publish(number,num,false))return false;
        }
        if(!client.publish(setAv,(flags&1)?"online":"offline",false)||
           !client.publish(clearAv,(flags&2)?"online":"offline",false))return false;
        lastDisplay=now;prev=flags;return true;
    }
};
