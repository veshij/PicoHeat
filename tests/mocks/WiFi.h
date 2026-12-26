#pragma once
#include "BrokerFixture.h"
enum {WL_CONNECTED=1};
struct IPAddress {
    int id=0;
    std::string toString()const{return "192.0.2.1";}
    bool isSet()const{return id!=0;}
    bool fromString(const char*){id=1;return true;}
};
struct MockWiFi {
    int calls=0;
    IPAddress localIP(){return {};}
    bool connected=true;
    int status(){return connected?WL_CONNECTED:0;}
    void beginNoBlock(const char*,const char*){}
    void disconnect(){}
    int RSSI(){return -50;}
    int hostByName(const char*,IPAddress &addr,int timeout){
        assert(timeout==400);
        addr.id=++calls;
        return calls>1;
    }
} WiFi;
struct Sntp {
    int server=0;
    void begin(IPAddress ip){server=ip.id;}
    bool running(){return server!=0;}
} NTP;
struct WiFiClient: TestTcp {
    inline static WiFiClient *primary=nullptr;
    inline static unsigned attempts=0;
    inline static bool acknowledgeDiscovery=false;
    using TestTcp::read;
    int read(){assert(available());return bytes[pos++];}
    size_t write(const uint8_t *p,size_t n){
        auto written=TestTcp::write(p,n);
        if(n==2 && p[0]==0xc0 && !p[1])feed({0xd0,0}); // PINGRESP
        return written;
    }
    int availableForWrite(){return 2048;}
    int connect(IPAddress ip,uint16_t port){
        if(!attempts++)primary=this;
        if(this!=primary){
            connack.clear();
            if(acknowledgeDiscovery)connack={0x20,2,0,0,0x40,2,0,1};
        }
        return TestTcp::connect(ip.id,port);
    }
};
