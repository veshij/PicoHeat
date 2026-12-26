#pragma once
#include "Version.h"
#include "Diagnostics.h"
#include <string.h>
namespace heat {
// This outbox retries telemetry only. It never initiates a COM read.
class RawQueue {
    static constexpr unsigned size=64;
    struct Entry {
        Diagnostics rx;
        uint64_t doneUs=0;
    } entries[size];
    unsigned head=0,count=0;
    uint32_t missed=0, sentAt=0;
    bool waiting=false;
    char lastFrame[1140]={};
    char boot[17]={};
    void pop(){head=(head+1)%size; --count; waiting=false;}
public:
    const char *bootId()const{return boot;}
    void begin(uint32_t high,uint32_t low){
        snprintf(boot,sizeof(boot),"%08lx%08lx",(unsigned long)high,(unsigned long)low);
    }
    void add(const Diagnostics &rx,uint64_t doneUs){
        if(count==size){pop();++missed;}
        Entry &e=entries[(head+count)%size];
        e.rx=rx; e.doneUs=doneUs; ++count;
    }
    unsigned pending()const{return count;}
    uint32_t dropped()const{return missed;}
    void reconnect(){waiting=false;}
    // A looped-back publication confirms broker receipt only, not archival to disk.
    void brokerEcho(const uint8_t *p,unsigned n){
        if(count && waiting && n && n==strlen(lastFrame) && !memcmp(p,lastFrame,n))pop();
    }
    template<class Client>
    bool flushOne(Client &mqtt,const char *topic,uint64_t nowUs){
        uint32_t ms=uint32_t(nowUs/1000);
        if(!count)return true;
        // The echo is byte-exact. Keep age_ms fixed until a new session.
        if(waiting){
            if(ms-sentAt<3500)return true;
            sentAt=ms;
            return mqtt.publish(topic,lastFrame,false);
        }
        const Entry &e=entries[head];
        auto &buf=lastFrame;
        int n=snprintf(buf,sizeof(buf),
            "{\"fw\":\"" PICOHEAT_VERSION "\",\"boot\":\"%s\",\"uptime_ms\":%llu,\"age_ms\":%llu,"
            "\"dropped\":%lu,\"rx\":",boot,(unsigned long long)(e.doneUs/1000),
            (unsigned long long)((nowUs-e.doneUs)/1000),(unsigned long)missed);
        if(n<=0||size_t(n)>=sizeof(buf)-2)return false;
        e.rx.format(buf+n,sizeof(buf)-n-1);
        size_t k=strlen(buf);
        if(k<=size_t(n)||buf[k-1]!='}')return false;
        buf[k]='}';buf[k+1]=0;
        if(!mqtt.publish(topic,buf,false))return false;
        waiting=true;sentAt=ms;
        return true;
    }
};
}
