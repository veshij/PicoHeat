#pragma once
#include "Version.h"
#include "Monitor.h"
#include "Settings.h"
#include "Setback.h"
#include "Diagnostics.h"
#include <bearssl/bearssl.h>
#include <EEPROM.h>
#include <pico/rand.h>

struct PollStatus {
    bool active,saved,locked;
    unsigned queued;
    uint32_t dropped;
    bool testGranted;
};

// A separate USB pairing record lives outside the 1.1 Wi-Fi settings.
class Remote {
    struct Pair { uint32_t magic; uint8_t key[32]; uint16_t check; } pair{};
    static constexpr int slot=352;
    uint32_t issued=0,started=0,lastPoll=0;
    uint8_t count=0,goal=0;
    char nonce[33]={},ack[33]={};
    const char *outcome="Idle";
    bool paired=false,dirty=true,readOnly=false;
    char control=0;
    void rotate(uint32_t now){
        issued=now;
        for(int i=0;i<4;++i)snprintf(nonce+8*i,9,"%08lx",(unsigned long)get_rand_32());
    }
    void sign(const char *domain,const void *p,size_t n,uint8_t (&tag)[32])const{
        br_hmac_key_context k; br_hmac_context ctx;
        br_hmac_key_init(&k,&br_sha256_vtable,pair.key,32);
        br_hmac_init(&ctx,&k,32);
        if(domain)br_hmac_update(&ctx,domain,strlen(domain));
        br_hmac_update(&ctx,p,n);
        br_hmac_out(&ctx,tag);
    }
public:
    heat::sb::Session setback;
    // Called after describe() has refreshed the challenge for this connection.
    bool describeSetback(char *dst,size_t n,bool locked){
        if(!paired)return false;
        const bool available=!locked && canSetback();
        int used=setback.describe(dst,n,available?nonce:"");
        if(used<2 || size_t(used)+75>=n)return false;
        uint8_t tag[32];
        sign("PicoHeat/1.14/setback/status|",dst,used,tag);
        static const char hex[]="0123456789abcdef";
        char signature[65]={};
        for(int i=0;i<32;i++){
            signature[2*i]=hex[tag[i]>>4];signature[2*i+1]=hex[tag[i]&15];
        }
        snprintf(dst+used-1,n-used+1,",\"mac\":\"%s\"}",signature);
        setback.dirty=false;
        return true;
    }
    void begin(){
        EEPROM.get(slot,pair);
        paired=pair.magic==0x50484332 && pair.check==heat::crc(pair.key,32);
    }
    bool provision(const char *hex){
        if(strlen(hex)!=64)return false;
        Pair p{};p.magic=0x50484332;
        for(int i=0;i<32;++i){
            int a=heat::nibble(hex[i*2]),b=heat::nibble(hex[2*i+1]);
            if(a<0||b<0)return false;
            p.key[i]=uint8_t((a<<4)|b);
        }
        p.check=heat::crc(p.key,32);
        if(!heat::saveRecord<slot>(EEPROM,p))return false;
        pair=p;paired=true;resetConnection();return true;
    }
    char takeControl(){char v=control;control=0;return v;}
    void localSample(const char *result){outcome=result;dirty=true;count=0;}
    bool isPaired()const{return paired;}
    bool running()const{return goal!=0;}
    bool changed()const{return dirty;}
    void requestReport(){dirty=true;}
    // USB read-only mode is latched for this boot, including network reconnects.
    void restrictToReads(){
        stop("Read only");
        readOnly=true;
    }
    bool readsOnly()const{return readOnly;}
    const char *mode(const PollStatus &poll)const{
        if(poll.locked)return "locked";
        if(running())return "running";
        if(!poll.active)return "paused";
        if(readOnly)return "read_only";
        if(!paired)return "unpaired";
        return poll.testGranted?"ready":"unavailable";
    }
    bool canSetback()const{return paired && !readOnly && !control && !running() && !setback.pending;}
    void end(const char *why){goal=0;outcome=why;dirty=true;}
    // A request signed before STOP must never restart a paused reader.
    void stop(const char *why){
        setback.cancel();
        nonce[0]=0;
        control=0;
        end(why);
    }
    void resetConnection(){
        const bool pausing=control=='0';
        stop(running()||control=='L'?"Disconnected":outcome);
        if(pausing)control='0'; // Complete an accepted pause even if its reply failed.
    }
    // A fresh, single-use challenge prevents retained commands from running
    // at boot or after reconnect. HMAC covers the verb and challenge.
    void receive(const uint8_t *msg,unsigned n,bool available,bool isSetback=false){
        uint32_t now=millis();
        const unsigned prefix=isSetback?5:1;
        const unsigned body=prefix+32;
        if(!paired||n!=body+64||!nonce[0]||now-issued>=10000||
           memcmp(msg+prefix,nonce,32)!=0)return;
        unsigned value=isSetback?heat::sb::parse(msg,5):0;
        if(isSetback){if(!value)return;}
        else if(msg[0]!='0'&&msg[0]!='1'&&msg[0]!='3'&&msg[0]!='L')return;
        uint8_t tag[32];
        sign(isSetback?"PicoHeat/1.14/setback/cmd|":nullptr,msg,body,tag);
        volatile unsigned bad=0;
        for(unsigned i=0;i<32;i++){
            int a=heat::nibble(msg[body+2*i]),b=heat::nibble(msg[body+1+2*i]);
            if(a<0||b<0)return;
            bad=bad | (tag[i]^((a<<4)|b));
        }
        if(bad)return;
        memcpy(ack,nonce,sizeof(ack));
        nonce[0]=0;dirty=true;
        if(isSetback){
            setback.receive(value,ack,now,available && canSetback());
            return;
        }
        if(msg[0]=='0'){stop("Pausing");control='0';count=0;return;}
        setback.cancel();
        if(running()||!available){outcome="Unavailable";return;}
        if(msg[0]=='L'){control='L';count=0;outcome="Enabling";return;}
        goal=msg[0]-'0';count=0;started=now;lastPoll=now-5000;
        outcome="Starting";
    }
    bool due(){
        uint32_t now=millis();
        if(!running())return false;
        if(now-started>=12200){end("Timed out");return false;}
        if(now-lastPoll<5000)return false;
        lastPoll=now;return true;
    }
    void sampled(const char *result,bool locked){
        outcome=result;dirty=true;
        if(++count>=goal||locked)goal=0;
    }
    bool describe(char *buf,size_t len,const PollStatus &status){
        const auto &[active,saved,locked,queued,dropped,testGranted]=status;
        uint32_t now=millis();
        if(paired&&(!nonce[0]||now-issued>=7000))rotate(now);
        heat::JsonBuffer j{buf,len};
        j.add("{\"fw\":\"" PICOHEAT_VERSION "\",\"build\":\"" PICOHEAT_BUILD "\",\"auto\":%s,\"boot_auto\":%s,\"queued\":%u,\"dropped\":%lu,\"mode\":\"%s\",\"read_only\":%s,\"nonce\":\"%s\",\"ack\":\"%s\",\"count\":%u,\"result\":\"%s\",\"rx\":",
                 active?"true":"false",saved?"true":"false",queued,(unsigned long)dropped,mode(status),readOnly?"true":"false",paired && testGranted?nonce:"",ack,unsigned(count),outcome);
        heat::diag.append(j);
        j.add("}");
        if(!j.left)return false;
        dirty=false;
        return true;
    }
};
