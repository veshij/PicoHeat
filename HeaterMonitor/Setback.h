#pragma once
#include "Version.h"
#include "Monitor.h"

namespace heat {
namespace sb {
constexpr unsigned Clear=0x7fff;
constexpr uint32_t requestLifetimeMs=6000;
// Only the two canonical forms are accepted. Raw addresses are never parameters.
inline unsigned parse(const uint8_t *p,unsigned n){
    if(n!=5)return 0;
    if(!memcmp(p,"C0000",5))return Clear;
    if(p[0]!='S')return 0;
    unsigned v=0;
    for(unsigned i=1;i<5;i++){
        if(p[i]<'0'||p[i]>'9')return 0;
        v=10*v+(p[i]-'0');
    }
    return (v>=100 && v<=2000)?v:0;
}
inline void makeWrite(uint8_t (&q)[8],unsigned v){
    q[0]=127;q[1]=6;q[2]=1;q[3]=0;q[4]=v>>8;q[5]=v;
    uint16_t c=crc(q,6);q[6]=c;q[7]=c>>8;
}
inline bool matches(const uint16_t *w){
    // Ignore only right padding. Refuse unexpected product IDs.
    char id[9]={};
    for(unsigned i=0;i<8;i++)id[i]=char(w[i/2]>>(8*(i%2)));
    for(int i=7;i>=0 && (id[i]==' '||id[i]==0);--i)id[i]=0;
    return !memcmp(id,"WV8860A\0",8)||!memcmp(id,"WV8860\0\0",8);
}
// The UI checks cached registers. A write must repeat both checks on fresh reads.
inline const char *productError(const uint16_t *product){
    if(!matches(product))return "Unknown model";
    const unsigned lo=product[5],hi=product[4];
    return !lo||lo>=hi||hi>2000?"Invalid limits":nullptr;
}
inline const char *snapshotError(const Reading &r,const uint16_t *product,const uint16_t *settings){
    const unsigned dial=r.regs[5],target=r.regs[10],before=settings[0];
    if(r.regs[7]||r.regs[6]||settings[2]||dial<100||dial>2000||target<100||target>dial)
        return "Not idle or fault";
    if(before==Clear)return target==dial?nullptr:"Dial mismatch";
    if(before<product[5]||before>product[4]||before!=target)return "Settings mismatch";
    return nullptr;
}
struct Session {
    uint32_t acceptedAt=0;
    // Legacy MQTT field "owned" is diagnostic only. Never use it for permission.
    unsigned pending=0,requested=0,confirmed=0;
    int before=-1,readback=-1,effective=-1;
    char ticket[33]={};
    bool attempted=false,echo=false,dirty=true;
    const char *result="Idle";
    void end(const char *why){result=why;dirty=true;pending=0;}
    void cancel(){if(pending)end("Cancelled");}
    void observe(unsigned value){
        if(confirmed && confirmed!=value){confirmed=0;dirty=true;}
    }
    void observe(const Reading &r,const uint16_t *settings){
        observe(r.regs[10]);
        if(settings)observe(settings[0]);
    }
    // Remote has verified the tag and consumed the single-use challenge.
    void receive(unsigned v,const char *nonce,uint32_t now,bool ready){
        memcpy(ticket,nonce,33);
        requested=v;before=readback=effective=-1;attempted=echo=false;
        end(ready?"Checking":"Unavailable");
        if(ready){pending=v;acceptedAt=now;}
    }
    int describe(char *buf,size_t n,const char *challenge)const{
        return snprintf(buf,n,"{\"fw\":\"" PICOHEAT_VERSION "\",\"challenge\":\"%s\",\"owned\":%u,\"id\":\"%s\","
            "\"result\":\"%s\",\"requested\":%u,\"before\":%d,\"readback\":%d,"
            "\"effective\":%d,\"attempted\":%s,\"echo\":%s}",
            challenge,confirmed,ticket,result,requested,before,readback,effective,
            attempted?"true":"false",echo?"true":"false");
    }
    // Called only when the TX FIFO has room for the first byte.
    bool beginWrite(uint32_t now){
        if(now-acceptedAt>=requestLifetimeMs)return false;
        confirmed=0;
        attempted=true;
        return true;
    }
    template<class Bus> void execute(Bus &bus){
        if(!pending)return;
        const unsigned v=pending;
        pending=0;
        uint16_t product[8],settings[3];
        Reading fresh;
        if(!bus.product(product))return end("No product data");
        if(const char *why=productError(product))return end(why);
        if(!bus.settings(settings))return end("No settings");
        before=settings[0];
        observe(before);
        if(!bus.live(fresh))return end("No live data");
        observe(fresh.regs[10]);
        if(const char *why=snapshotError(fresh,product,settings))return end(why);
        const unsigned dial=fresh.regs[5],target=fresh.regs[10];
        // A currently active, consistent bench override can be changed or
        // released across boots, regardless of which client set it.
        if(v==Clear){
            if(before==Clear){
                readback=before;effective=target;
                return end("Already clear");
            }
        }else{
            // The physical dial and product range bound the absolute Setback.
            // A previous reduction must not become a new upper limit.
            if(v<100||v<product[5]||v>product[4]||v>dial)return end("Outside Setback range");
            if(v==target){
                readback=before;
                effective=target;
                return end("Already at target");
            }
        }
        echo=bus.writeOnce(*this);
        if(!attempted)return end(bus.error);
        // A lost echo does not imply that the write failed. Never retransmit.
        uint16_t after[3];
        if(!bus.settings(after))return end("Readback unavailable");
        readback=after[0];
        Reading observed;
        if(bus.live(observed))effective=observed.regs[10];
        if(after[1]!=settings[1]||after[2]!=settings[2]||readback!=int(v))
            return end("Readback mismatch");
        if(!echo)return end("Readback only");
        if(effective!=int(v==Clear?dial:v)||observed.problems||observed.regs[6]||observed.regs[5]!=dial)return end("Target unconfirmed");
        confirmed=v==Clear?0:v;
        end("Verified");
    }
};
}
}
