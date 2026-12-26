#pragma once
#include "Banks.h"
#include "Setback.h"
namespace direct {
inline constexpr uint16_t mqttPort=1883;
// Separate record. Do not leak the laptop MQTT login to the HA broker, or
// overwrite that login on upgrade. The previous Wi-Fi credentials stay at 0.
struct Profile {
    static constexpr int slot=512;
    uint32_t magic;
    char host[16],user[65],password[97];
    uint16_t checksum;
    bool valid()const{
        return magic==0x48413131 && host[0] && user[0] && password[0] &&
            !host[15]&&!user[64]&&!password[96] &&
            checksum==heat::crc(reinterpret_cast<const uint8_t*>(this),offsetof(Profile,checksum));
    }
    bool fill(const char *s){
        const char *p=strchr(s,' '); if(!p||p==s||p-s>15)return false;
        const char *q=strchr(p+1,' '); if(!q||q==p+1||q-p>65||!q[1]||strlen(q+1)>96)return false;
        for(auto i=s;*i;i++)if(i!=p&&i!=q&&(*i<33||*i>126))return false;
        *this=Profile{};
        magic=0x48413131;
        memcpy(host,s,p-s);memcpy(user,p+1,q-p-1);strcpy(password,q+1);
        checksum=heat::crc(reinterpret_cast<const uint8_t*>(this),offsetof(Profile,checksum));
        return valid();
    }
};
static_assert(Profile::slot+sizeof(Profile)<=768);
struct Permissions {bool set=false,clear=false;unsigned floor=0,ceiling=0;};
inline Permissions allowed(const heat::Reading &r,const heat::sb::Session &sb,
                           const uint16_t *prod,const uint16_t *settings){
    if(!prod||!settings||sb.pending||heat::sb::productError(prod)||
       heat::sb::snapshotError(r,prod,settings))return {};
    unsigned lo=prod[5],hi=prod[4],dial=r.regs[5];
    const bool active=settings[0]!=heat::sb::Clear;
    if(hi>dial)hi=dial;
    if(hi>1550)hi=1550;
    if(lo<550)lo=550;
    return {lo<=hi,active,lo,hi};
}
struct Gate {
    static constexpr uint32_t echoWindow=3500;
    uint64_t last=0;
    uint32_t pingAt=0,goodAt=0;
    bool sent=false,seen=false;
    char token[17]={};
    bool due(uint32_t now)const{
        return (!sent&&!seen) || now-pingAt >= (sent?echoWindow:1500u);
    }
    void challenge(uint32_t now,uint32_t high,uint32_t low){
        snprintf(token,sizeof(token),"%08lx%08lx",(unsigned long)high,(unsigned long)low);
        if(!ready(now))seen=false; // Expired echoes must stay expired across millis() wrap.
        pingAt=now;sent=true;
    }
    void echo(const uint8_t *p,unsigned n,uint32_t now){
        if(sent && n==16 && now-pingAt<echoWindow && !memcmp(p,token,16)){
            goodAt=pingAt;seen=true;sent=false;
        }
    }
    bool ready(uint32_t now)const{return seen && now-goodAt<5000;}
    static constexpr uint64_t earliestUtc=1704067200000ULL;
    static constexpr uint32_t futureToleranceMs=2000;
    // The broker echo confirms connectivity. Check HA's own timestamp separately.
    unsigned accept(const uint8_t *p,unsigned n,bool clear,uint8_t header,uint32_t now,
                    Permissions permission,uint64_t utcMs){
        if(header!=0x30||utcMs<earliestUtc||n<16||n>26||p[13]!='|')return 0;
        uint64_t t=0;
        for(unsigned i=0;i<13;i++){
            if(p[i]<'0'||p[i]>'9')return 0;
            t=t*10+p[i]-'0';
        }
        if(t<=last || t>utcMs+futureToleranceMs ||
           (utcMs>=t && utcMs-t>=heat::sb::requestLifetimeMs))return 0;
        if(!ready(now))permission={};
        if(clear){
            if(n!=19||memcmp(p+14,"PRESS",5))return 0;
            last=t;
            return permission.clear?heat::sb::Clear:0;
        }
        unsigned i=14,v=0;
        for(;i<n&&p[i]>='0'&&p[i]<='9';i++){
            if(i>=17)return 0;
            v=v*10+p[i]-'0';
        }
        if(i<16)return 0;
        v*=10;
        if(i<n){
            if(p[i++]!='.'||i>=n||p[i]<'0'||p[i]>'9')return 0;
            v+=p[i++]-'0';
            while(i<n)if(p[i++]!='0')return 0;
        }
        // Consume a well-formed request even when the current limits deny it.
        last=t;
        if(!permission.set||!v||v<permission.floor||v>permission.ceiling)return 0;
        return v;
    }
};
}
