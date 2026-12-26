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
    void printf(const char*,...){}
    std::string line;
    void println(const char *msg){line=msg;}
    void begin(int){}
    int available(){return 0;}
    int read(){return -1;}
    void flush(){}
} Serial;
uint64_t time_us_64(){return uint64_t(tick)*1000;}
static long utc=0;
static int simulatedTime(timeval *tv,void*){tv->tv_sec=utc;return 0;}
#define gettimeofday simulatedTime
#include "../HeaterMonitor/HeaterMonitor.ino"
#undef gettimeofday

static void timeSync(){
    history::Archive a;
    a.sync(0);a.sync(59999);
    assert(WiFi.calls==1 && !NTP.server);
    a.sync(60000);assert(NTP.server==2 && !a.utcMs());
    a.sync(120000);assert(NTP.server==3);
    utc=1800000000;
    a.sync(200000);assert(WiFi.calls==3 && a.utcMs()==1800000000000ULL);
    utc=0;
    a.sync(0xfffffff0u);a.sync(59983);assert(WiFi.calls==4);
    a.sync(59984);assert(NTP.server==5);
    puts("PASS SNTP retries DNS loss and silent server, stops on valid UTC and handles wrap");
}
int main(){
    timeSync();
    cfg.magic=0x484d4302;cfg.port=1883;
    strcpy(cfg.ssid,"bench");cfg.check=cfg.checksum();
    direct::Profile profile{};
    assert(profile.fill("192.0.2.10 example fixture"));
    EEPROM.put(direct::Profile::slot,profile);
    net.begin(cfg);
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

    assert(net.remote.provision("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"));
    assert(net.remote.canSetback());
    net.remote.setback.pending=1290;
    usbCommand("START COM READ ONLY");
    assert(Serial.line=="STARTED" && timer10.enabled && !timer10.saved);
    assert(!net.remote.setback.pending && !net.remote.canSetback());
    usbCommand("STOP");
    usbCommand("LOCAL AUTO 10");
    assert(timer10.enabled && timer10.saved && !net.remote.canSetback());
    loop();
    assert(stats.valid && frames && !writes);
    puts("PASS USB read-only cancels pending control and permits polling across STOP and Resume");
}
