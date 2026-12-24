#pragma once
#include "History.h"

namespace history {
// PubSubClient 2.8 consumes one packet per loop(), byte by byte, including
// PUBACK. Capture only a complete MQTT 3.1.1 PUBACK for this iteration.
struct AckTap {
    uint8_t first[4]={};
    unsigned used=0;
    void reset(){used=0;}
    void observe(int v){
        if(v<0)return;
        if(used<4)first[used]=uint8_t(v);
        if(used<=4)++used;
    }
    unsigned id()const{
        return used==4 && first[0]==0x40 && first[1]==2 ? (first[2]<<8)|first[3] : 0;
    }
};

struct Json {
    char *p;
    size_t left;
    bool ok=true;
    void append(const char *fmt,...){
        if(!ok)return;
        va_list args;va_start(args,fmt);
        int n=vsnprintf(p,left,fmt,args);va_end(args);
        if(n<0||size_t(n)>=left){ok=false;return;}
        left-=n;p+=n;
    }
};
inline bool format(const Page &p,uint32_t epoch,char *out,size_t size){
    Json j{out,size};
    j.append("{\"v\":1,\"boot\":\"%08lx%08lx\",\"page\":%lu,\"samples\":[",
        (unsigned long)p.hi,(unsigned long)p.lo,(unsigned long)p.seq);
    for(unsigned i=0;i<p.count;i++){
        j.append("%s{\"cycle\":%lu,\"up_s\":%lu,\"utc\":",i?",":"",
                 (unsigned long)p.cycle[i],(unsigned long)p.uptime[i]);
        if(epoch)j.append("%llu",(unsigned long long)epoch+p.uptime[i]);else j.append("null");
        j.append(",\"r\":[");
        for(unsigned k=0;k<15;k++)j.append("%s%u",k?",":"",unsigned(p.regs[i][k]));
        j.append("]}");
    }
    j.append("]}");
    return j.ok;
}

// One non-retained QoS 1 packet at a time. No command topics, callbacks or
// heater bus access. On a short write or timeout retire the TCP connection.
struct Uploader {
    uint32_t sent=0,seq=0,timeouts=0;
    uint16_t packet=0x8000; // distinct from this session's small SUBSCRIBE ids
    bool waiting=false,started=false;
    void reconnect(){waiting=false;started=false;}
    template<class Store> void received(Store &s,unsigned id){
        if(waiting && id==packet){
            s.acknowledge(seq);waiting=false;
        }
    }
    template<class Store,class Socket>
    bool pump(Store &s,Socket &socket,const char *topic,uint32_t now){
        if(!s.active())return true;
        if(waiting){
            if(uint32_t(now-sent)<12000)return true;
            ++timeouts;waiting=false;return false;
        }
        if(!s.pending || (started && uint32_t(now-sent)<100))return true;
        Page p;
        if(!s.peek(p))return true;
        size_t n=strlen(topic);
        if(!n||n>100)return false;
        static uint8_t bytes[1536];
        char *body=(char*)bytes+3+4+n;
        if(!format(p,s.origin(p),body,sizeof(bytes)-7-n))return false;
        size_t remaining=4+n+strlen(body);
        unsigned start=remaining<128?1:0;
        bytes[start]=0x32;
        if(start)bytes[2]=uint8_t(remaining);
        else {bytes[1]=uint8_t((remaining&127)|128);bytes[2]=uint8_t(remaining>>7);}
        bytes[3]=0;bytes[4]=uint8_t(n);memcpy(bytes+5,topic,n);
        if(++packet<0x8000)packet=0x8000;
        bytes[5+n]=packet>>8;bytes[6+n]=uint8_t(packet);
        if(socket.write(bytes+start,remaining+3-start)!=remaining+3-start)return false;
        seq=p.seq;waiting=started=true;sent=now;
        return true;
    }
};
}
