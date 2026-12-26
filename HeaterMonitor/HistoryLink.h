#pragma once
#include "History.h"
#include "JsonBuffer.h"

namespace history {
inline bool format(const Page &p,uint32_t epoch,char *out,size_t size){
    heat::JsonBuffer j{out,size};
    j.add("{\"v\":1,\"boot\":\"%08lx%08lx\",\"page\":%lu,\"samples\":[",
        (unsigned long)p.hi,(unsigned long)p.lo,(unsigned long)p.seq);
    for(unsigned i=0;i<p.count;i++){
        j.add("%s{\"cycle\":%lu,\"up_s\":%lu,\"utc\":",i?",":"",
                 (unsigned long)p.cycle[i],(unsigned long)p.uptime[i]);
        if(epoch)j.add("%llu",(unsigned long long)epoch+p.uptime[i]);else j.add("null");
        j.add(",\"r\":[");
        for(unsigned k=0;k<15;k++)j.add("%s%u",k?",":"",unsigned(p.regs[i][k]));
        j.add("]}");
    }
    j.add("]}");
    return j.left!=0;
}

// One non-retained QoS 1 packet at a time. No command topics, callbacks or
// heater bus access. Never reuse a packet ID while an ACK might arrive.
struct Uploader {
    uint32_t sent=0,seq=0,timeouts=0;
    uint16_t packet=0x8000; // distinct from this session's small SUBSCRIBE ids
    bool waiting=false,started=false;
    uint32_t delayedAt=0,backoff=0;
    bool delayed=false;
    void defer(uint32_t now){
        delayedAt=now;delayed=true;
        backoff=!backoff?60000u:backoff>=480000u?900000u:backoff*2;
    }
    // Charge a lost in-flight page once, starting at disconnect, not next login.
    void disconnected(uint32_t now){
        if(waiting && !delayed)defer(now);
        waiting=started=false;
    }
    template<class Store> void received(Store &s,unsigned id){
        if(waiting && id==packet){
            s.acknowledge(seq);waiting=false;delayed=false;backoff=0;
        }
    }
    template<class Store,class Client>
    bool pump(Store &s,Client &client,heat::Payload &body,const char *topic,uint32_t now){
        if(!s.active())return true;
        if(delayed){
            if(uint32_t(now-delayedAt)<backoff)return true;
            // Keep the delay marked until disconnect so it is not charged twice.
            if(waiting)return false;
            delayed=false;
        }
        if(waiting){
            // Accept late ACKs and keep live telemetry running during backoff.
            if(uint32_t(now-sent)>=12000){++timeouts;defer(now);}
            return true;
        }
        if(!s.pending || (started && uint32_t(now-sent)<100))return true;
        Page p;
        if(!s.peek(p))return true;
        if(!format(p,s.origin(p),body,sizeof(body)))return false;
        if(++packet<0x8000)packet=0x8000;
        if(!client.publish(topic,body,false,packet)){
            defer(now);return false;
        }
        seq=p.seq;waiting=started=true;sent=now;
        return true;
    }
};
}
