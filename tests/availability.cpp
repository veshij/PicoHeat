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
struct StubBroker {
    std::map<std::string,std::string> packets;
    uint16_t subscribe(const char*){return ++id;}
    unsigned id=100;
    bool publish(const char* topic,const char* text,bool retain){
        assert(!retain);packets[topic]=text;return true;
    }
};
#include "../HeaterMonitor/HA.h"
#include "../HeaterMonitor/LocalPoll.h"
static void check(unsigned setting,unsigned target,unsigned fault,unsigned heat,
                  bool expectedSet,bool expectedClear){
    Remote remote;
    assert(remote.provision("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"));
    HA ha;StubBroker client;
    ha.begin("ph_0123456789ABCDEF_com");
    assert(ha.start(client));
    heat::Reading r;
    r.regs[5]=1310;r.regs[6]=heat;r.regs[7]=fault;r.regs[10]=target;r.target=target;
    uint16_t prod[]={22103,14392,12342,8257,1550,550,500,0};
    uint16_t settings[]={uint16_t(setting),32767,0};
    const std::string base="picoheat/ph_0123456789ABCDEF_com/ha/";
    uint64_t utc=1800000000000ULL;
    heat::Stats stats;
    stats.sample(tick,true,false);
    heat::Payload body;
    auto refresh=[&](){
        auto live=heat::LocalPoll::current(stats,tick)?&r:nullptr;
        assert(ha.refresh(client,body,remote,live,{true,true,false,0,0,true},true,utc));
    };
    auto verify=[&](bool set,bool clear){
        assert(client.packets.at(base+"setback/ready")== (set?"online":"offline"));
        assert(client.packets.at(base+"clear/ready")== (clear?"online":"offline"));
        assert(!remote.setback.pending && !remote.setback.attempted && !remote.setback.confirmed);
    };
    ha.permission=direct::allowed(r,prod,settings);
    refresh();verify(false,false);
    std::string echo=client.packets.at(ha.ping);
    tick+=1500;refresh();verify(false,false);
    assert(client.packets.at(ha.ping)==echo);
    tick+=500;
    ha.input(ha.ping,reinterpret_cast<const uint8_t*>(echo.c_str()),echo.size(),0x30,remote,utc);
    utc=0;refresh();verify(false,false);
    utc=1800000000000ULL;
    refresh();verify(false,false);
    ha.acknowledge(99,true);refresh();verify(false,false);
    ha.acknowledge(102,true);refresh();verify(false,expectedClear);
    ha.acknowledge(101,true);refresh();verify(expectedSet,expectedClear);
    if(expectedSet && expectedClear){
        auto send=[&](int offset,const char *value,bool clear=false,uint64_t clock=1800000000000ULL){
            auto data=std::to_string(utc+offset)+"|"+value;
            ha.input(clear?ha.clear:ha.set,(const uint8_t*)data.data(),data.size(),0x30,remote,clock);
        };
        if(target==1300){
            auto locked=remote;
            auto view=ha;
            locked.restrictToReads();
            locked.resetConnection();
            assert(view.refresh(client,body,locked,&r,{true,true,false,0,0,true},false,utc));
            assert(client.packets.at(view.setAv)=="offline" && client.packets.at(view.clearAv)=="offline");
            assert(!locked.setback.pending && !locked.setback.attempted);
            for(const char *value:{"129.0","PRESS"}){
                auto msg=std::to_string(utc)+"|"+value;
                auto attempt=view;
                attempt.input(value[0]=='P'?view.clear:view.set,(const uint8_t*)msg.data(),
                              msg.size(),0x30,locked,utc);
                assert(attempt.rejected && !locked.setback.pending);
            }
            refresh();verify(true,true);
            puts("PASS USB read-only blocks both HA controls after reconnect");
        }
        send(-60015,"129.0");send(-6000,"PRESS",true);send(2001,"129.0");
        send(500,"bad");send(700,"other",true);send(0,"129.0",false,0);
        assert(!remote.setback.pending && !ha.gate.last);
        if(target==1310){
            auto &sb=remote.setback;
            send(-5000,"131.0");
            assert(sb.pending==1310 && !remote.canSetback());
            // A valid snapshot alone cannot re-enable either control during a request.
            ha.permission=direct::allowed(r,prod,settings);
            assert(ha.permission.set && ha.permission.clear);
            refresh();
            assert(client.packets.at(ha.setAv)=="offline" && client.packets.at(ha.clearAv)=="offline");
            sb.confirmed=1310;sb.end("Verified");
            assert(remote.canSetback());
            refresh();
            auto status=[&](const char *part){return client.packets.at(ha.status).find(part)!=std::string::npos;};
            assert(status("\"sb_request\":\"Verified\""));
            send(-4900,"132.0");
            refresh();
            assert(!sb.pending && status("\"sb_request\":\"Rejected\"") && status("\"sb_result\":\"Verified\""));
            send(-4900,"129.0");
            assert(!sb.pending);
            send(-4800,"129.0");
            assert(sb.pending==1290);
            refresh();
            assert(status("\"sb_request\":\"Checking\""));
            sb.cancel();
            assert(status("\"sb_owned\":131.0"));
            uint16_t cleared[]={heat::sb::Clear,32767,0};
            heat::banks.observed(heat::Settings,cleared,55,tick);
            sb.dirty=false;
            sb.observe(r,heat::banks.values(heat::Settings));
            assert(sb.dirty && !sb.confirmed && r.target==1310);
            refresh();assert(status("\"sb_owned\":null"));
            char report[512];sb.describe(report,sizeof report,"");
            assert(strstr(report,"\"owned\":0,"));
            sb.confirmed=1300;
            sb.observe(r,nullptr);assert(!sb.confirmed);
            ha.permission=direct::allowed(r,prod,settings);
            puts("PASS rejected HA request after Verified, replay, new request and external clear at unchanged target");
        }
        send(-3100,"129.0");
        assert(remote.setback.pending==1290 && tick-remote.setback.acceptedAt==3100);
        remote.setback.cancel();ha.permission=direct::allowed(r,prod,settings);
        send(-3100,"129.0");assert(!remote.setback.pending);
        send(2000,"PRESS",true);assert(remote.setback.pending==heat::sb::Clear);
        assert(tick==remote.setback.acceptedAt);
        remote.setback.cancel();ha.permission=direct::allowed(r,prod,settings);
    }
    if(target==1300)assert(client.packets.at(base+"setback/state")=="130.0");
    if(target==1300 && expectedSet){
        stats.sample(tick,false,false);
        refresh();verify(false,false);
        assert(client.packets.at(ha.number)=="None" && r.target==1300);
        stats.sample(tick,true,false);
        r.regs[10]=r.target=settings[0]=1290;
        refresh();verify(true,true);
        assert(client.packets.at(ha.number)=="129.0");
        stats.last=tick-heat::LocalPoll::lifetime-1;
        refresh();verify(false,false);
        assert(client.packets.at(ha.number)=="None");
        stats.sample(tick,true,false);
        puts("PASS HA invalid readback and stale sample reset the number, fresh readings restore it");
        r.regs[5]=r.regs[10]=r.target=1600;
        settings[0]=heat::sb::Clear;
        ha.permission=direct::allowed(r,prod,settings);
        refresh();verify(true,false);
        assert(client.packets.at(ha.number)=="None");
        r.regs[10]=r.target=settings[0]=1290;
        ha.permission=direct::allowed(r,prod,settings);
        refresh();verify(true,true);
        assert(client.packets.at(ha.number)=="129.0");
        assert(ha.start(client));
        ha.permission=direct::allowed(r,prod,settings);
        refresh();verify(false,false);
        auto ping=client.packets.at(ha.ping);
        ha.input(ha.ping,(const uint8_t*)ping.data(),ping.size(),0x30,remote,utc);
        ha.acknowledge(101,true);refresh();verify(false,false);
        ha.acknowledge(105,false);
        ha.acknowledge(105,true); // A duplicate cannot override a refusal.
        ha.acknowledge(106,true);
        refresh();verify(false,true);
        const char msg[]="1800000000000|130.0";
        ha.input(ha.set,(const uint8_t*)msg,strlen(msg),0x30,remote,utc);
        assert(!remote.setback.pending);
        tick+=2000;
        puts("PASS HA number 130 -> unknown -> 129, reconnect and denied set with working clear");
    }
    tick+=3000; // 5 s since sending the challenge, including the 2 s echo delay.
    refresh();verify(false,false);
}
int main(){
    check(1300,1300,0,0,true,true);
    check(1310,1310,0,0,true,true);
    check(32767,1310,0,0,true,false);
    check(1300,1290,0,0,false,false);
    check(1300,1300,1,0,false,false);
    check(1300,1300,0,1,false,false);
    puts("PASS HA timestamp bounds, transit budget, missing clock, malformed timestamps and replay");
    puts("PASS HA readiness with 2 s echo, 5 s expiry, fresh session, 130/131, dial, clear, mismatch, faults, heat and lost broker echo");
}
