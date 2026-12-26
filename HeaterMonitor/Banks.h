#pragma once
#include "Version.h"
#include "Monitor.h"
#include "JsonBuffer.h"

namespace heat {
struct Region { uint8_t bank,start,count; const char *path; };
enum RegionId {Product,Settings,Cycles,Major,Minor,Problem,Mapping,Calibration,Info,Factory,Unknown,Regions};
inline constexpr Region regions[]={
    {3,0,8,"3"},{1,0,3,"1"},{4,72,24,"4/cycles"},{4,0,32,"4/major"},
    {4,64,8,"4/minor"},{6,0,21,"6"},{7,0,21,"7"},{4,32,32,"4/calibration"},
    {4,96,32,"4/info"},{2,0,6,"2"},{5,0,6,"5"}
};
static_assert(sizeof(regions)/sizeof(*regions)==Regions);
struct BankJson : JsonBuffer {
    void temp(const char *key,uint16_t v){
        if(v==0x7fff || v==0xffff)add(",\"%s\":null",key);
        else add(",\"%s\":%.1f",key,int16_t(v)/10.0);
    }
    void decode(unsigned id,const uint16_t *w){
        if(id==Product){
            char s[9]={};unsigned n=0;
            for(;n<8;++n){
                unsigned c=(w[n/2]>>(8*(n%2)))&255;
                if(!c||c==255)break;
                s[n]=(c>=32&&c<127&&c!='"'&&c!='\\')?char(c):'?';
            }
            while(n&&s[n-1]==' ')s[--n]=0;
            if(n)add(",\"model\":\"%s\"",s);else add(",\"model\":null");
            temp("setback_max_f",w[4]);temp("setback_min_f",w[5]);
            temp("hysteresis_max_f",w[6]);temp("hysteresis_min_f",w[7]);
        }else if(id==Settings){
            temp("setback_f",w[0]);temp("hysteresis_override_f",w[1]);
            add(",\"problem_word\":%u",unsigned(w[2]));
        }else if(id==Factory){
            add(",\"command_byte\":%u,\"status_byte\":%u,\"argument\":%u",
                w[0]&255u,unsigned(w[0]>>8),unsigned(w[1]));
        }else if(id==Cycles){
            int count=0;bool valid=true;
            for(int i=0;i<46;i++){
                unsigned b=(w[i/2]>>(8*(i%2)))&255;
                if(!b && i==count)++count;
                else if(b!=255)valid=false;
            }
            add(",\"long_raw\":%u",unsigned(w[23]));
            if(valid)add(",\"short_count\":%d",count);else add(",\"short_count\":null");
            if(valid&&w[23]!=65535)add(",\"cycles_estimate\":%u",count+47u*(w[23]+1u));
            else add(",\"cycles_estimate\":null");
        }else if(id==Major||id==Minor){
            add(",\"events\":[");
            unsigned entries=0;
            for(unsigned i=0;i<(id==Major?16u:8u);++i){
                uint32_t x=id==Major?(w[2*i]|(uint32_t(w[2*i+1])<<16)):w[i];
                if(x==(id==Major?0xffffffffu:0xffffu))continue;
                if(entries++)add(",");
                add("{\"slot\":%u,\"%s\":%u,\"%s\":%lu}",i,id==Major?"mask":"index",
                    unsigned(x&255),id==Major?"cycle":"short_count",(unsigned long)(x>>8));
            }
            add("]");
        }else if(id==Calibration){
            for(int i=0;i<2;i++){
                auto v=w+8+8*i;
                add(",\"%s\":{\"pilot\":%u,\"low\":%u,\"hot\":%u,\"very_hot\":%u,"
                    "\"mcu_offset\":%d,\"checksum\":%u}",i?"backup":"primary",
                    unsigned(v[1]),unsigned(v[2]),unsigned(v[3]),unsigned(v[4]),
                    int(int16_t(v[5])),unsigned(v[7]>>8));
            }
            add(",\"pilot_bytes\":[");
            for(unsigned j=53;j<=61;j++)add("%s%u",j==53?"":",",(w[j/2]>>(8*(j%2)))&255u);
            add("],\"dco_backup\":%u",unsigned(w[31]));
        }else if(id==Info){
            add(",\"dco_16\":%u,\"dco_12\":%u,\"dco_8\":%u,\"dco_1\":%u",
                unsigned(w[28]),unsigned(w[29]),unsigned(w[30]),unsigned(w[31]));
        }
    }
};
class Banks {
    struct Snapshot {
        uint16_t data[32]={};
        uint32_t first=0,last=0;
        uint64_t ended=0;
        const char *err=nullptr;
        unsigned code=0,failedAt=0;
        uint32_t retryMs=0;
        bool dirty=false;
    } samples[Regions];
    uint16_t staging[32]={};
    uint64_t lastPartMs=0;
    unsigned pending=(1u<<Regions)-1,active=Regions,offset=0,tries=0,prev=0,next=0;
    uint32_t startCycle=0,period=0;
    bool initialized=false,wasRefresh=false;
    unsigned refresh=0,nextRefresh=Product;
    // Both queues select whole blocks in round-robin order.
    static unsigned take(unsigned &queue,unsigned &cursor){
        while(!(queue&(1u<<cursor)))cursor=(cursor+1)%Regions;
        const unsigned id=cursor;
        queue&=~(1u<<id);
        cursor=(cursor+1)%Regions;
        return id;
    }
    uint16_t lastDial=0,lastTarget=0;
public:
    // No partial block or cached control limits may cross a polling pause.
    void reset(){*this=Banks{};}
    const uint16_t *values(unsigned i)const{
        return i<Regions && samples[i].ended && !samples[i].err?samples[i].data:nullptr;
    }
    // Maintain HA permission inputs independently of the five-minute event scan.
    // A refresh uses the regular extra read slot and never interrupts a block.
    void refreshControl(uint64_t ms,const Reading &r){
        // Manual polls and silent controllers can leave a block open indefinitely.
        if(active!=Regions && offset && ms-lastPartMs>=60000){
            // Yield the slot so slow manual reads cannot starve other banks.
            pending|=1u<<active;
            active=Regions;
        }
        const bool changed=r.regs[5]!=lastDial || r.regs[10]!=lastTarget;
        lastDial=r.regs[5];lastTarget=r.regs[10];
        // Transient failures restart the complete snapshot in a regular
        // extra slot. Never hammer unsupported registers on an exception.
        for(unsigned id=Major;id<Regions;id++){
            const auto &s=samples[id];
            if(active!=id && s.retryMs && ms-s.ended>=s.retryMs)pending|=1u<<id;
        }
        for(unsigned id=Product;id<=Settings;id++){
            const auto &s=samples[id];
            if(!s.ended || (pending&(1u<<id)) || active==id)continue;
            const uint64_t age=ms-s.ended;
            if((s.err && age>=30000) ||
               (id==Settings && !s.err && (changed || age>=60000)))
                refresh|=1u<<id;
        }
    }
    // Each valid base scan permits at most one fixed FC04 request.
    bool select(uint32_t now,const Reading &r){
        if(!initialized){period=now;initialized=true;}
        if(now-period>=300000u){pending|=1u<<Cycles;period=now;}
        if(unsigned(r.problems)&~prev)pending|=(1u<<Major)|(1u<<Minor);
        prev=r.problems;
        if(active==Regions){
            // Alternate with an ordinary block when control values keep changing.
            if(!refresh && !pending)return false;
            wasRefresh=refresh && (!pending || !wasRefresh);
            active=wasRefresh?take(refresh,nextRefresh):take(pending,next);
            offset=tries=0;
            startCycle=r.cycle;
        }
        return true;
    }
    unsigned bank()const{return regions[active].bank;}
    unsigned base()const{return regions[active].start+offset;}
    unsigned words()const{unsigned n=regions[active].count-offset;return n>8?8:n;}
    bool accept(const uint8_t *p,size_t n){
        return active!=Regions && decodeRead(p,n,words(),staging+offset);
    }
    void finish(bool ok,const char *result,unsigned code,uint32_t cycle,uint64_t ms){
        auto &s=samples[active];
        if(ok){
            tries=0;offset+=words();
            if(offset<regions[active].count){lastPartMs=ms;return;}
            memcpy(s.data,staging,offset*sizeof(uint16_t));
        }else if(!code && ++tries<2)return;
        if(!ok && !code && active>=Major){
            if(!s.retryMs)s.retryMs=60000;
            else s.retryMs=s.retryMs>=480000?900000:s.retryMs*2;
        }else s.retryMs=0;
        s.err=ok?nullptr:result;s.code=code;s.failedAt=base();
        s.first=startCycle;s.last=cycle;s.ended=ms;s.dirty=true;
        active=Regions;
    }
    void observed(unsigned id,const uint16_t *data,uint32_t cycle,uint64_t ms){
        if(id!=Settings && id!=Product)return;
        auto &s=samples[id];
        s.first=s.last=cycle;s.ended=ms;s.code=s.failedAt=0;s.dirty=true;
        s.err=data?nullptr:"Invalid reply";
        if(data)memcpy(s.data,data,regions[id].count*sizeof(uint16_t));
    }
    void replay(){for(auto &s:samples)if(s.ended)s.dirty=true;}
    bool format(unsigned i,const char *boot,uint64_t now,char *dst,size_t n)const{
        if(i>=Regions||!samples[i].ended)return false;
        const auto &s=samples[i];const auto &r=regions[i];
        BankJson j{{dst,n}};
        j.add("{\"fw\":\"" PICOHEAT_VERSION "\",\"boot\":\"%s\",\"bank\":%d,\"base\":%d,\"count\":%d,"
              "\"first_cycle\":%lu,\"cycle\":%lu,\"age_ms\":%llu,",boot,r.bank,r.start,r.count,
              (unsigned long)s.first,(unsigned long)s.last,(unsigned long long)(now-s.ended));
        if(s.err)j.add("\"ok\":false,\"error\":\"%s\",\"exception\":%u,\"failed_at\":%u",s.err,s.code,s.failedAt);
        else{
            j.add("\"ok\":true,\"words\":[");
            for(unsigned k=0;k<r.count;k++)j.add("%s%u",k?",":"",unsigned(s.data[k]));
            j.add("]");j.decode(i,s.data);
        }
        j.add("}");
        return j.left!=0;
    }
    template<class Client>
    bool publishOne(Client &mqtt,Payload &body,const char *id,const char *boot,uint64_t now){
        for(unsigned i=0;i<Regions;i++)if(samples[i].dirty){
            char topic[100];
            snprintf(topic,sizeof(topic),"picoheat/%s/bank/%s",id,regions[i].path);
            if(!format(i,boot,now,body,sizeof(body))||!mqtt.publish(topic,body,false))return false;
            samples[i].dirty=false;break;
        }
        return true;
    }
};
inline Banks banks;
}
