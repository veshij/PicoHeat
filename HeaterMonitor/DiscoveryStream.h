#pragma once
#include <stdint.h>
#include <string.h>
#include "Schema.h"

namespace direct {
// One retained QoS 1 PUBLISH per clean, dedicated MQTT 3.1.1 connection.
// No subscriptions, other packets or keepalive writes on this stream. The
// primary connection continues to service telemetry and session commands.
struct DiscoveryJob {
    enum Phase {Idle, Delay, Sending, Ack};
    Phase phase=Idle;
    bool confirmed=false;
    uint32_t attempts=0, failures=0, sent=0, completed=0, retryMs=0;
    const char *error="none";
    const char *state() const {
        switch(phase){
            case Delay:return "scheduled";
            case Sending:return "sending";
            case Ack:return "puback";
            default:return confirmed?"confirmed":"idle";
        }
    }
    bool busy()const{return phase==Sending||phase==Ack;}
    void schedule(uint32_t now,uint32_t delayMs){
        phase=Delay;mark=now;retryMs=delayMs;
    }
    template<class Link> void reset(Link &link){
        if(busy())link.close();
        phase=Idle;confirmed=false;sent=0;
    }
    template<class Link> void newSession(Link &link,uint32_t now){
        reset(link);
        schedule(now,5000);
    }
    void birth(uint32_t now){
        // A birth during an outstanding upload is covered by that upload.
        if(phase==Idle)schedule(now,2000);
    }
    template<class Link> void step(Link &link,uint32_t now,bool canOpen,
                                   const char *topic,const char *id,const char *session){
        if(phase==Idle)return;
        if(phase==Delay){
            if(!canOpen||now-mark<retryMs)return;
            ++attempts;sent=0;
            const size_t n=strlen(topic);
            if(!n||n>160||!*id||strlen(id)>39||strlen(session)!=32)
                return fail(link,now,"format");
            if(!link.open())return fail(link,now,"connect");
            uint32_t left=4+n+sizeof(schema)-1+ids*(strlen(id)-1)+sessions*31;
            used=0;
            chunk[used++]=0x33;
            do{
                uint8_t b=left&127;left>>=7;
                chunk[used++]=b|(left?128:0);
            }while(left);
            chunk[used++]=uint8_t(n>>8);chunk[used++]=uint8_t(n);
            memcpy(chunk+used,topic,n);used+=n;
            chunk[used++]=0;chunk[used++]=1;
            offset=sub=ackPos=0;
            mark=progress=now;phase=Sending;
            return;
        }
        if(!link.connected())return fail(link,now,"closed");
        if(phase==Ack){
            static constexpr uint8_t ack[]={0x40,2,0,1};
            while(ackPos<sizeof(ack) && link.available()){
                if(link.read()!=ack[ackPos++])return fail(link,now,"bad_ack");
            }
            if(ackPos==sizeof(ack)){
                link.close();confirmed=true;++completed;phase=Idle;
            }else if(now-mark>=10000)return fail(link,now,"ack_timeout");
            return;
        }
        if(now-mark>=60000 || now-progress>=10000)return fail(link,now,"stalled");
        const int room=link.room();
        if(room<=0)return;
        while(used<sizeof(chunk) && schema[offset]){
            const char c=schema[offset];
            if(c=='$'||c=='@'){
                const char *s=c=='$'?id:session;
                chunk[used++]=s[sub++];
                if(!s[sub]){sub=0;++offset;}
            }else{chunk[used++]=c;++offset;}
        }
        if(size_t(room)<used)return;
        const size_t wrote=link.write(chunk,used);
        sent+=wrote;
        if(wrote!=used)return fail(link,now,"short_write");
        progress=now;used=0;
        if(!schema[offset]){mark=now;phase=Ack;}
    }
private:
    uint32_t mark=0,progress=0;
    size_t used=0,offset=0,sub=0,ackPos=0;
    uint8_t chunk[1152];
    template<class Link> void fail(Link &link,uint32_t now,const char *why){
        link.close();++failures;error=why;
        schedule(now,30000);
    }
};
}
