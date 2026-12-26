#pragma once
#include "Monitor.h"
#include <stdarg.h>

namespace history {
// Independently verifiable, write-once, aligned NOR pages. No mutable head sector.
// Pages 0..14 contain batches. Page 15 checkpoints the cumulative broker ACK.
constexpr uint32_t Data=0x31484a50, Done=0x31414a50;
struct Page {
    uint32_t magic,seq,hi,lo,epoch,count;
    uint32_t uptime[6],cycle[6];
    uint16_t regs[6][15];
    uint32_t checksum;
    uint32_t crc32()const{
        uint32_t c=0xffffffffu;
        auto bytes=reinterpret_cast<const uint8_t*>(this);
        for(unsigned i=0;i<252;++i){
            c^=bytes[i];
            for(unsigned j=0;j<8;++j)c=(c>>1)^((c&1)?0xedb88320u:0u);
        }
        return ~c;
    }
};
static_assert(sizeof(Page)==256 && offsetof(Page,checksum)==252);

inline bool blank(const void *p){
    auto b=static_cast<const uint8_t*>(p);
    for(unsigned i=0;i<256;i++)if(b[i]!=255)return false;
    return true;
}
template<class Storage,unsigned Sectors=768>
class Journal {
    static constexpr uint32_t slots=Sectors*15;
    Storage &disk;
    Page building{};
    uint8_t sizes[slots]={};
    uint32_t head=1,tail=1,epoch=0,hi=0,lo=0;
    bool enabled=false;
    static uint32_t index(uint32_t id){return (id-1)%slots;}
    static uint32_t physical(uint32_t id){return index(id)/15*16+index(id)%15;}
    bool valid(const Page &p,unsigned pos)const{
        if(!p.seq || p.seq>0xffff0000u || p.checksum!=p.crc32())return false;
        if(pos%16==15)return p.magic==Done && p.seq%15==0 && physical(p.seq)+1==pos;
        return p.magic==Data && p.count>=1 && p.count<=6 && physical(p.seq)==pos;
    }
    void skip(){while(tail<head&&!sizes[index(tail)])++tail;}
    bool write(unsigned pos,Page &p){
        p.checksum=p.crc32();
        return blank(disk.at(pos)) && disk.program(pos,&p) && !memcmp(disk.at(pos),&p,sizeof(p));
    }
    void fail(){enabled=false;++errors;}
public:
    uint32_t pending=0,overwritten=0,bad=0,errors=0,acked=0,stored=0,skipped=0;
    explicit Journal(Storage &s):disk(s){}
    bool active()const{return enabled;}
    unsigned buffered()const{return building.count;}
    uint32_t first()const{return tail;}
    uint32_t next()const{return head;}
    uint32_t timeBase()const{return epoch;}
    void clock(uint32_t uptime,uint32_t utc){
        if(utc>=1704067200u && utc>uptime)epoch=utc-uptime;
    }
    uint32_t origin(const Page &p)const{
        if(p.epoch)return p.epoch;
        return (p.hi==hi&&p.lo==lo)?epoch:0;
    }
    bool begin(uint32_t high,uint32_t low,bool writable=true){
        hi=high;lo=low;
        if(!disk.ready()){fail();return false;}
        bool unknown=false;
        uint32_t last=0,checkpoint=0;
        for(unsigned sector=0;sector<Sectors;sector++){
            bool used=false,recognized=false;
            for(unsigned j=0;j<16;j++){
                unsigned pos=sector*16+j;
                Page p;memcpy(&p,disk.at(pos),sizeof(p));
                if(blank(&p))continue;
                used=true;
                if(!valid(p,pos)){
                    ++bad;
                    if(p.magic==Data||p.magic==Done)recognized=true;
                    continue;
                }
                recognized=true;
                if(j==15){if(p.seq>checkpoint)checkpoint=p.seq;}
                else if(p.seq>last)last=p.seq;
            }
            // Refuse to format an unrelated non-empty partition.
            if(used&&!recognized)unknown=true;
        }
        if(checkpoint>last)last=checkpoint;
        head=last+1;
        // A torn non-first page may not be programmed a second time.
        while(index(head)%15 && !blank(disk.at(physical(head))))++head;
        uint32_t oldest=head>slots?head-slots:1;
        tail=checkpoint>=oldest?checkpoint+1:oldest;
        for(uint32_t n=oldest;n<head;++n){
            Page p;memcpy(&p,disk.at(physical(n)),sizeof(p));
            if(p.seq==n && valid(p,physical(n))){
                sizes[index(n)]=p.count;stored+=p.count;
                if(n>=tail)pending+=p.count;
            }
        }
        skip();
        // Keep verified pages available to USB even if writes are unsafe.
        if(unknown){fail();return false;}
        enabled=writable;return true;
    }
    void add(const heat::Reading &r,uint32_t seconds){
        if(!enabled){++skipped;return;}
        unsigned i=building.count++;
        building.uptime[i]=seconds;building.cycle[i]=r.cycle;
        memcpy(building.regs[i],r.regs,sizeof(r.regs));
        if(building.count==6)flush();
    }
    void service(uint32_t seconds){
        if(building.count && seconds-building.uptime[0]>=60)flush();
    }
    void flush(){
        if(!enabled||!building.count)return;
        if(head>0xffff0000u){fail();return;}
        const unsigned pos=physical(head);
        if(pos%16==0){
            bool used=false;
            for(unsigned i=0;i<16;i++)used|=!blank(disk.at(pos+i));
            const bool erased=!used || disk.erase(pos/16);
            // A failed erase may leave some or all of the old pages intact.
            if(head>slots){
                for(uint32_t seq=head-slots;seq<head-slots+15;++seq){
                    auto &count=sizes[index(seq)];
                    Page old;
                    if(!count || (!erased && read(seq,old)))continue;
                    stored-=count;
                    if(seq>=tail){overwritten+=count;pending-=count;}
                    count=0;
                }
                skip();
            }
            if(!erased){fail();return;}
        }
        building.magic=Data;building.seq=head;building.hi=hi;building.lo=lo;building.epoch=epoch;
        if(!write(pos,building)){fail();return;}
        sizes[index(head)]=building.count;
        pending+=building.count;stored+=building.count;
        ++head;building=Page{};
    }
    bool peek(Page &p){
        if(!enabled)return false;
        while(tail<head){
            unsigned pos=physical(tail);
            memcpy(&p,disk.at(pos),sizeof(p));
            if(p.seq==tail&&valid(p,pos))return true;
            ++bad;pending-=sizes[index(tail)];stored-=sizes[index(tail)];
            sizes[index(tail)]=0;++tail;skip();
        }
        return false;
    }
    bool acknowledge(uint32_t seq){
        if(!enabled||tail>=head||seq!=tail)return false;
        unsigned n=sizes[index(seq)];
        acked+=n;pending-=n;++tail;skip();
        if(seq%15==0){
            Page marker{};marker.magic=Done;marker.seq=seq;
            if(!write(physical(seq)+1,marker))++errors;
        }
        return true;
    }
    // Physical archive also remains readable after successful delivery.
    bool read(uint32_t seq,Page &p)const{
        if(!seq||seq>=head||head-seq>slots||!disk.ready())return false;
        memcpy(&p,disk.at(physical(seq)),sizeof(p));
        return p.seq==seq&&valid(p,physical(seq));
    }
};
}
