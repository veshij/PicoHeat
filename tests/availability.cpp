// No networking, GPIO or writes. Exercise the actual HA availability publisher
// with a new session on every case, including the observed bench snapshot.
#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <cstdio>
static uint32_t tick=8000;
uint32_t millis(){return tick;}
void delay(uint32_t n){tick+=n;}
struct WiFiClient {
    virtual int read(){return -1;}
    virtual size_t write(const uint8_t *,size_t n){return n;}
    bool connected(){return false;}
    int availableForWrite(){return 2048;}
};
struct PubSubClient {
    std::map<std::string,std::string> packets;
    bool subscribe(const char*,int){return true;}
    bool publish(const char* topic,const char* text,bool retain){
        assert(!retain);packets[topic]=text;return true;
    }
};
#include "../HeaterMonitor/HA.h"
static void check(unsigned setting,unsigned target,unsigned fault,unsigned heat,
                  bool expectedSet,bool expectedClear){
    Remote remote;
    assert(remote.provision("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"));
    HA ha;PubSubClient client;
    ha.begin("ph_0123456789ABCDEF_com");
    assert(ha.start(client));
    heat::Reading r;
    r.regs[5]=1310;r.regs[6]=heat;r.regs[7]=fault;r.regs[10]=target;r.target=target;
    uint16_t prod[]={22103,14392,12342,8257,1550,550,500,0};
    uint16_t settings[]={uint16_t(setting),32767,0};
    const std::string base="picoheat/ph_0123456789ABCDEF_com/ha/";
    auto refresh=[&](){assert(ha.refresh(client,remote,r,true,true,false,0,0,true));};
    auto verify=[&](bool set,bool clear){
        assert(client.packets.at(base+"setback/ready")== (set?"online":"offline"));
        assert(client.packets.at(base+"clear/ready")== (clear?"online":"offline"));
        assert(!remote.setback.pending && !remote.setback.attempted && !remote.setback.confirmed);
    };
    ha.permission=direct::allowed(r,remote.setback,prod,settings);
    refresh();verify(false,false);
    std::string echo=client.packets.at(ha.ping);
    ha.input(ha.ping,reinterpret_cast<const uint8_t*>(echo.c_str()),echo.size(),0x30,remote);
    refresh();verify(expectedSet,expectedClear);
    if(target==1300)assert(client.packets.at(base+"setback/state")=="130.0");
    tick+=5100;
    refresh();verify(false,false);
}
int main(){
    check(1300,1300,0,0,true,true);
    check(1310,1310,0,0,true,true);
    check(32767,1310,0,0,true,false);
    check(1300,1290,0,0,false,false);
    check(1300,1300,1,0,false,false);
    check(1300,1300,0,1,false,false);
    puts("PASS HA readiness with fresh session, 130/131, dial, clear, mismatch, faults, heat and lost broker echo");
}
