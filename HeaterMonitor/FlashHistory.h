#pragma once
#include "Version.h"
#include "HistoryLink.h"
#include <hardware/flash.h>
#include <pico/time.h>
#include <time.h>
#include <sys/time.h>
#include "Settings.h"
extern "C" uint8_t _FS_start, _FS_end;
namespace history {
// Arduino-Pico 6.5.0, Pico 2 W 4 MiB / 3 MiB FS. No LittleFS or OTA here.
// Single sketch core. Match the EEPROM driver's interrupt / core exclusion.
struct Flash {
    static constexpr uint32_t base=0xfe000,end=0x3fe000;
    static_assert(FLASH_PAGE_SIZE==256 && FLASH_SECTOR_SIZE==4096 && end-base==768*4096);
    bool ready()const{
        return uintptr_t(&_FS_start)==XIP_BASE+base && uintptr_t(&_FS_end)==XIP_BASE+end &&
               uintptr_t(_EEPROM_start)==XIP_BASE+end;
    }
    const void *at(unsigned pos)const{return (const void*)(uintptr_t(XIP_BASE)+base+pos*256);}
    bool program(unsigned pos,const Page *page){
        if(!ready()||pos>=768*16)return false;
        noInterrupts();
        rp2040.idleOtherCore();
        flash_range_program(base+pos*256,(const uint8_t*)page,256);
        rp2040.resumeOtherCore();
        interrupts();
        return true;
    }
    bool erase(unsigned sector){
        if(!ready()||sector>=768)return false;
        noInterrupts();
        rp2040.idleOtherCore();
        flash_range_erase(base+sector*4096,4096);
        rp2040.resumeOtherCore();
        interrupts();
        for(unsigned i=0;i<16;i++)if(!blank(at(16*sector+i)))return false;
        return true;
    }
};

struct Archive {
    Flash flash;
    Journal<Flash> log{flash};
    Uploader link;
    char topic[90]={},statusTopic[96]={};
    static constexpr uint32_t dnsInterval=60000;
    uint32_t lastReport=0,lastDns=0u-dnsInterval;
    static uint32_t seconds(){return uint32_t(time_us_64()/1000000);}
    uint64_t utcMs()const{
        timeval tv{};
        if(!NTP.running() || gettimeofday(&tv,nullptr)!=0 || tv.tv_sec<1704067200)return 0;
        return uint64_t(tv.tv_sec)*1000+tv.tv_usec/1000;
    }
    void begin(const char *id,uint32_t hi,uint32_t lo,bool writable){
        snprintf(topic,sizeof(topic),"picoheat/%s/history",id);
        snprintf(statusTopic,sizeof(statusTopic),"%s/status",topic);
        log.begin(hi,lo,writable);
    }
    void sample(const heat::Reading &r){
        uint32_t up=seconds();
        log.clock(up,uint32_t(time(nullptr)));
        log.add(r,up);
    }
    void tick(){
        uint32_t up=seconds();
        log.clock(up,uint32_t(time(nullptr)));
        log.service(up);
    }
    // SNTP polls one address. Resolve again until the clock is valid.
    void sync(uint32_t now){
        if(now-lastDns<dnsInterval || utcMs())return;
        lastDns=now;
        IPAddress addr;
        if(WiFi.hostByName("pool.ntp.org",addr,400)==1 && addr.isSet())NTP.begin(addr);
    }
    const char *status(){
        static char text[410];
        snprintf(text,sizeof(text),
          "{\"fw\":\"" PICOHEAT_VERSION "\",\"active\":%s,\"utc_known\":%s,\"stored\":%lu,\"buffered\":%u,"
          "\"pending\":%lu,\"acked\":%lu,\"overwritten\":%lu,\"bad_pages\":%lu,"
          "\"errors\":%lu,\"skipped\":%lu,\"timeouts\":%lu,\"next_page\":%lu,\"capacity\":69120}",
          log.active()?"true":"false",log.timeBase()?"true":"false",
          (unsigned long)log.stored,log.buffered(),(unsigned long)log.pending,
          (unsigned long)log.acked,(unsigned long)log.overwritten,(unsigned long)log.bad,
          (unsigned long)log.errors,(unsigned long)log.skipped,(unsigned long)link.timeouts,
          (unsigned long)log.next());
        return text;
    }
    void exportPage(unsigned long seq){
        Page p;static char buf[1400];
        if(log.read(seq,p)&&format(p,log.origin(p),buf,sizeof(buf)))Serial.println(buf);
        else Serial.println("NO PAGE");
    }
    template<class Client>
    bool pump(Client &client,heat::Payload &body,bool fresh){
        uint32_t now=millis();
        if(fresh || now-lastReport>=10000){
            if(!client.publish(statusTopic,status(),false))return false;
            lastReport=now;
        }
        // Give SNTP a short initial window. Never hold up an offline log indefinitely.
        if(!log.timeBase() && seconds()<30)return true;
        return link.pump(log,client,body,topic,now);
    }
};
}
