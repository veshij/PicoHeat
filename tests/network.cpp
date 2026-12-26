// Drive the actual scheduler through a stalled second connection, without a board.
#include <sys/time.h>
#include <cstdio>
#include <WiFi.h>
#include "../HeaterMonitor/Monitor.h"
#include "mocks/PioFixture.h"
uint32_t micros(){return tick*1000;}
struct Chip {
    const char *getChipID(){return "0123456789ABCDEF";}
    void reboot(){assert(false);}
    void idleOtherCore(){}
    void resumeOtherCore(){}
} rp2040;
struct Console {
    template<class... Args> void printf(const char *fmt,Args... args){
        char buf[512];
        snprintf(buf,sizeof(buf),fmt,args...);
        previous=line;
        line=buf;
    }
    std::string line,previous;
    void println(const char *msg){line=msg;}
    void begin(int){}
    int available(){return 0;}
    int read(){return -1;}
    void flush(){}
} Serial;
uint64_t time_us_64(){return uint64_t(tick)*1000;}
static long utc=0;
static int simulatedTime(timeval *tv,void*){tv->tv_sec=utc;return utc<0?-1:0;}
#define gettimeofday simulatedTime
#include "../HeaterMonitor/HeaterMonitor.ino"
#undef gettimeofday

static void timeSync(){
    history::Archive a;
    a.sync(0);a.sync(59999);
    assert(WiFi.calls==1 && !NTP.server);
    a.sync(60000);assert(NTP.server==2 && !a.utcMs());
    a.sync(120000);assert(NTP.server==3);
    utc=-1;a.tick();assert(!a.log.timeBase());
    utc=1800000000;a.tick();
    auto base=a.log.timeBase();assert(base==utc-a.seconds());
    utc=-1;a.tick();assert(a.log.timeBase()==base);
    utc=1800000000;
    a.sync(200000);assert(WiFi.calls==3 && a.utcMs()==1800000000000ULL);
    utc=0;
    a.sync(0xfffffff0u);a.sync(59983);assert(WiFi.calls==4);
    a.sync(59984);assert(NTP.server==5);
    puts("PASS SNTP retries DNS loss and silent server, stops on valid UTC and handles wrap");
}
int main(){
    timeSync();
    for(auto cmd:{"LOCAL AUTO 10","START COM READ ONLY"}){
        usbCommand(cmd);
        assert(Serial.line=="PROFILE REQUIRED" && !timer10.enabled && !timer10.saved && EEPROM.writes==0);
    }
    cfg.magic=0x484d4302;cfg.port=1883;
    strcpy(cfg.ssid,"bench");cfg.check=cfg.checksum();
    direct::Profile profile{};
    assert(profile.fill("192.0.2.10 example fixture"));
    EEPROM.put(direct::Profile::slot,profile);
    net.begin(cfg);
    assert(cfg.ok() && !strcmp(net.brokerHost(),profile.host));
    auto run=[&](){net.tick(cfg,stats,current,false,reader.locked,timer10);};
    run();run();
    assert(WiFiClient::primary);
    auto &tcp=*WiFiClient::primary;
    assert(tcp.up && WiFiClient::attempts==1 && net.attempts==1);
    tick+=5000;
    tcp.feed({0x90,3,0,1,0,0x30,8,0,4,'d'});
    run(); // SUBACK followed by an unparsed tail
    run(); // Incomplete packet
    assert(WiFiClient::attempts==1);
    tick+=10;
    tcp.feed({'e','m','o','O','K'});
    const auto start=tick;
    run();
    assert(!tcp.available() && WiFiClient::attempts==2 && tick-start>=4000);
    run();
    assert(tcp.up && net.attempts==1 && !strcmp(net.stage,"ready"));
    puts("PASS Network defers silent Discovery CONNECT until main packet is complete");

    usbCommand("PAIR TEST 000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    assert(Serial.line=="PAIRED" && !tcp.up && net.remote.canSetback());
    tick+=15000;run();
    assert(tcp.up && net.attempts==2 && tcp.wire.find("/setback/cmd")!=std::string::npos);
    auto count=[&](const char *part){
        unsigned n=0;
        for(auto p=tcp.wire.find(part);p!=std::string::npos;p=tcp.wire.find(part,p+1))++n;
        return n;
    };
    assert(count("\"challenge\":\"\"")==1);
    tcp.feed({0x90,3,0,7,0x80});run();run();
    assert(count("/setback/status")==2 && count("\"challenge\":\"\"")==2);
    net.offline();tick+=15000;run();
    tcp.feed({0x90,3,0,7,0});run();run(); // A PINGRESP may precede SUBACK.
    assert(count("/setback/status")==2 && count("\"challenge\":\"\"")==1);
    puts("PASS USB pairing renews the session and waits for signed Setback SUBACK");

    assert(count("\"test_subscription\":\"pending\"") && count("\"nonce\":\"\"")==count("/test/status"));
    timer10.set(true,tick);timer10.started(tick);
    tcp.feed({0x90,3,0,1,0x80});run();run();
    assert(count("\"test_subscription\":\"denied\"") && count("\"mode\":\"unavailable\"")==2);
    assert(count("\"nonce\":\"\"")==count("/test/status"));
    assert(count("\"challenge\":\"\"")<count("/setback/status"));
    // A late success for the refused packet cannot grant access.
    tcp.feed({0x90,3,0,1,0});run();
    assert(!count("\"mode\":\"ready\""));
    net.offline();tick+=15000;timer10.started(tick);run();
    assert(tcp.up && count("\"mode\":\"unavailable\"")==2);
    tcp.feed({0x90,3,0,1,0});run();run();
    assert(count("\"test_subscription\":\"granted\"") && count("\"mode\":\"ready\"")==2);
    assert(count("\"nonce\":\"\"")<count("/test/status"));
    assert(count("\"challenge\":\"\"")==count("/setback/status"));
    timer10.set(false,tick);
    puts("PASS signed polling and Setback subscriptions are independent across reconnect");

    net.remote.setback.pending=1290;
    usbCommand("START COM READ ONLY");
    assert(Serial.line=="STARTED" && timer10.enabled && !timer10.saved);
    assert(!net.remote.setback.pending && !net.remote.canSetback());
    usbCommand("INFO");
    assert(Serial.line.find("PicoHeat 1.15 ")==0);
    assert(Serial.line.find("build=coremqtt-dev read_only=1")!=std::string::npos);
    overrideF=32767;
    loop();
    assert(count("\"mode\":\"read_only\",\"read_only\":true")==2);
    assert(stats.valid && pinsReleased());
    const auto beforeSave=EEPROM.writes;
    usbCommand("LCD?");assert(Serial.line=="UNKNOWN");
    usbCommand("RX?");assert(Serial.line=="UNKNOWN");
    // The generic SAVE parser rejects the obsolete argument even with fresh data.
    usbCommand("SAVE COM AUTOSTART");assert(Serial.line=="INVALID");
    assert(EEPROM.writes==beforeSave && timer10.enabled && !timer10.saved);
    usbCommand("READ");assert(Serial.line.find("COM ACTIVE ")==0);
    assert(count("/raw{") && count("\"rx\":{"));
    puts("PASS retired USB commands leave polling and flash unchanged, READ and MQTT diagnostics remain");
    assert(net.remote.readsOnly() && !net.remote.canSetback() && !writes);
    auto nextScan=[](){
        tick=timer10.last+10000;
        loop();
        assert(stats.valid && pinsReleased() && !writes);
    };
    for(int i=1;i<=3;i++){
        tick=timer10.last+5000;
        loop();
        assert(count("/state{")==i);
        if(i<3)nextScan();
    }
    assert(heat::banks.values(heat::Product) && heat::banks.values(heat::Settings));
    assert(q[2]==4 && q[3]==72 && !heat::banks.values(heat::Cycles));
    net.offline();
    nextScan();
    assert(net.attempts==5 && count("/state{")==1 && !net.remote.canSetback());
    assert(q[2]==4 && q[3]==80);
    usbCommand("STOP");loop();
    assert(!heat::banks.values(heat::Product) && !heat::banks.values(heat::Settings));
    assert(count("\"mode\":\"paused\",\"read_only\":true")==2);
    tick+=3600000;
    usbCommand("LOCAL AUTO 10");
    assert(timer10.enabled && timer10.saved && !net.remote.canSetback());
    loop();
    assert(heat::banks.values(heat::Product) && !heat::banks.values(heat::Settings));
    nextScan();assert(heat::banks.values(heat::Settings));
    nextScan();assert(q[2]==4 && q[3]==72 && !heat::banks.values(heat::Cycles));
    puts("PASS one state per poll, matching USB and MQTT modes, fresh banks after Pause");

    // Isolate the network from the scheduler so reconnect cannot trigger a new poll.
    nextScan(); // Allow the reconnect throttle to expire after the simulated hour offline.
    timer10.set(false,tick);
    WiFiClient::acknowledgeDiscovery=true;
    net.offline();run();
    assert(tcp.up && count("/state{")==1);
    tick+=5000;
    for(int i=0;i<130;i++)run();
    assert(count("\"discovery\":\"confirmed\"")==1 && count("/state{")==1);
    net.offline();tick+=15000;run();
    assert(tcp.up && stats.valid && !heat::LocalPoll::current(stats,tick));
    assert(count("/state{")==0 && count("/ha/availabilityonline")==0);
    puts("PASS reconnect sends a current sample once, Discovery and stale reconnect send none");

    tcp.stop(0);run();
    usbCommand("NET?");
    assert(Serial.previous.find("stage=reconnect ")!=std::string::npos);
    assert(Serial.line.find("last=connection ")!=std::string::npos && !tcp.up);
    tick+=15000;run();
    assert(tcp.up && !strcmp(net.stage,"ready"));
    WiFi.connected=false;run();run();
    usbCommand("NET?");
    assert(Serial.previous.find("stage=wifi ")!=std::string::npos);
    assert(Serial.line.find("last=wifi ")!=std::string::npos && !tcp.up);
    WiFi.connected=true;tick+=15000;run();
    assert(tcp.up && !strcmp(net.stage,"ready"));
    puts("PASS NET? clears ready on TCP and Wi-Fi loss and recovers after reconnect");
}
