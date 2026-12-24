#pragma once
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
    void ack(const uint8_t *data,unsigned n){
        if(!count||!waiting)return;
        char id[32];
        int len=snprintf(id,sizeof(id),"%s:%lu",boot,(unsigned long)entries[head].rx.seq);
        if(len>0 && n==unsigned(len) && !memcmp(id,data,n))pop();
    }
    template<class Client>
    bool flushOne(Client &mqtt,const char *topic,uint64_t nowUs,bool needAck){
        uint32_t ms=uint32_t(nowUs/1000);
        if(!count||(waiting && ms-sentAt<3500))return true;
        const Entry &e=entries[head];
        auto &buf=lastFrame;
        int n=snprintf(buf,sizeof(buf),
            "{\"fw\":\"1.13\",\"boot\":\"%s\",\"uptime_ms\":%llu,\"age_ms\":%llu,"
            "\"dropped\":%lu,\"rx\":",boot,(unsigned long long)(e.doneUs/1000),
            (unsigned long long)((nowUs-e.doneUs)/1000),(unsigned long)missed);
        if(n<=0||size_t(n)>=sizeof(buf)-2)return false;
        e.rx.format(buf+n,sizeof(buf)-n-1);
        size_t k=strlen(buf);
        if(k<=size_t(n)||buf[k-1]!='}')return false;
        buf[k]='}';buf[k+1]=0;
        if(!mqtt.publish(topic,buf,false))return false;
        if(needAck){waiting=true;sentAt=ms;}
        else pop();
        return true;
    }
};
}
