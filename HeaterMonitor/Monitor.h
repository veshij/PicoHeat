#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace heat {
struct Reading {
    uint16_t regs[15]={}; // Bank 0, R0 through R14 in request order.
    uint32_t cycle=0;
    bool heat=false;
    int tank=-1, target=-1, problems=-1;  // tenths of F, -1 unavailable
};
struct Stats {
    bool valid=false, heating=false;
    uint32_t last=0, starts=0;
    uint64_t runtime=0;
    void sample(uint32_t now, bool good, bool on) {
        uint32_t dt=now-last;
        // Don't interpret missing samples as a new start, or fill in long gaps.
        if(valid && good && dt<=15000) {
            if(heating) runtime+=dt;
            if(!heating && on) ++starts;
        }
        last=now; valid=good; heating=good && on;
    }
};
inline uint16_t crc(const uint8_t *p,size_t n) {
    uint16_t c=0xffff;
    while(n--){
        c^=*p++;
        for(int i=0;i<8;++i) c=(c&1)?(c>>1)^0xa001:c>>1;
    }
    return c;
}
// Two fixed read-only requests. The two lengths also distinguish a late reply.
enum class Part { First, Second };
constexpr unsigned base(Part p){return p==Part::First?0:8;}
constexpr unsigned words(Part p){return p==Part::First?8:7;}
constexpr unsigned length(Part p){return 5+words(p)*2;}
// All FC04 reads use the same frame, whether scheduled or part of a preflight.
inline void makeRead(uint8_t (&q)[8],unsigned bank,unsigned offset,unsigned count){
    q[0]=0x7f; q[1]=4; q[2]=bank; q[3]=offset; q[4]=0; q[5]=count;
    const uint16_t c=crc(q,6);
    q[6]=c; q[7]=c>>8;
}
inline uint16_t be16(const uint8_t *p){return (uint16_t(p[0])<<8)|p[1];}
inline bool decodeRead(const uint8_t *p,size_t n,unsigned count,uint16_t *out){
    if(!count || count>8 || n!=5+2*count || p[0]!=0x7f ||
       p[1]!=4 || p[2]!=2*count || crc(p,n))return false;
    for(unsigned i=0;i<count;i++)out[i]=be16(p+3+2*i);
    return true;
}
struct Scan {
    Reading next{};
    bool first=false,complete=false;
    bool accept(const uint8_t *p,size_t n,Part part){
        if(complete || (part==Part::Second)!=first)return false;
        if(!decodeRead(p,n,words(part),next.regs+base(part)))return false;
        if(part==Part::First){first=true;return true;}
        complete=true;
        return true;
    }
    bool commit(Reading &out,uint32_t cycle){
        if(!complete)return false;
        int tank=next.regs[3],target=next.regs[10];
        if(tank<100||tank>2400||target>2000||(target>1&&target<100))return false;
        next.tank=tank; next.target=target<2?-1:target;
        next.heat=(next.regs[6]&0x3f)!=0;
        next.problems=next.regs[7]; next.cycle=cycle;
        out=next;return true;
    }
};
struct Config {
    uint32_t magic;
    char ssid[33],key[65],host[64],user[65],pass[97];
    uint16_t port;
    uint8_t autostart;
    uint8_t reserved;
    uint16_t check;
    uint16_t checksum()const{return crc((const uint8_t*)this,offsetof(Config,check));}
    bool ok()const {
        return magic==0x484d4302 && port && autostart<=1 && !reserved && check==checksum() && !(ssid[32]|key[64]|host[63]|user[64]|pass[96]);
    }
};
inline int nibble(char c){
    return c>='0'&&c<='9'?c-'0':(c>='a'&&c<='f'?c-'a'+10:-1);
}
inline bool parseConfig(const char *s,Config &c){
    const size_t n=sizeof(Config)*2;
    if(strlen(s)!=n) return false;
    for(size_t i=0;i<n;i+=2){
        int a=nibble(s[i]),b=nibble(s[i+1]);
        if(a<0||b<0)return false;
        ((uint8_t*)&c)[i/2]=(a<<4)|b;
    }
    return c.ok();
}
static_assert(sizeof(Config)==336 && offsetof(Config,check)==332,"USB settings layout");
}
