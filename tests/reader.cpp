// Host reader fixture. No SDK, pins, USB or network.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cassert>
#include <initializer_list>
#include "../HeaterMonitor/Monitor.h"
static uint32_t tick=100;
uint32_t millis(){return tick;}
uint32_t micros(){return tick*1000;}
uint64_t time_us_64(){return micros();}
void delay(uint32_t dt){tick+=dt;}
#include "mocks/PioFixture.h"
#include "../HeaterMonitor/Reader.h"
struct Sink {
    unsigned entries=0,fc06=0;
    uint32_t lastSeq=0;
    void record(const heat::Diagnostics &d,uint64_t){
        assert(!d.overflow && d.seq);
        if(entries)assert(d.seq==lastSeq+1);
        lastSeq=d.seq;
        ++entries;
        if(d.function==6)++fc06;
    }
} sink;
void testDeadline(unsigned desired,unsigned age,unsigned stall,Fault failure=Fault::None){
    tick=100; // Includes wraparound when acceptedAt predates this epoch.
    sink={};frames=writes=0;stallMs=stall;fault=failure;overrideF=1300;
    Reader reader;
    heat::Reading r;
    heat::sb::Session session;
    session.confirmed=1300;
    session.receive(desired,"0123456789abcdef0123456789abcdef",tick-age,true);
    assert(reader.setback(session,sink,r));
    assert(pinsReleased());
    assert(sink.entries==frames && sink.fc06==writes);
    if(stall>80){
        assert(!session.attempted && !writes && frames==4 && !strcmp(session.result,"TX timeout"));
    }else if(age+1200+stall>=6000){
        assert(!session.attempted && !writes && frames==4 && session.confirmed==1300);
        assert(!strcmp(session.result,"Expired") && r.target==1300);
    }else{
        assert(session.attempted && writes==1 && frames==8 && overrideF==desired);
        assert(!strcmp(session.result,failure==Fault::LostEcho?"Readback only":"Verified"));
    }
}
static void testRxOverflow(){
    Reader reader;
    heat::Reading r;
    overrideF=1300;
    fault=Fault::RxOverflow;
    assert(!reader.benchRead(r,true) && !reader.locked && pinsReleased());
    const auto &d=heat::diag;
    assert(d.overflow && !strcmp(d.result,"FIFO overflow"));
    assert(d.base==8 && d.total==heat::length(heat::Part::Second) && !heat::crc(d.bytes,d.total));
    assert(r.tank==-1 && !r.cycle);
    fault=Fault::None;
    assert(reader.benchRead(r,true) && !heat::diag.overflow && r.tank==1299 && pinsReleased());
    puts("PASS RX FIFO overflow rejects a valid frame and clears on the next scan");
}
int main(){
    testRxOverflow();
    for(unsigned v:{1290u,heat::sb::Clear}){
        testDeadline(v,4799,0);
        testDeadline(v,4800,0);
        testDeadline(v,4840,0);
        testDeadline(v,4799,1);
        testDeadline(v,100,90);
        testDeadline(v,100,0,Fault::LostEcho);
    }
    heat::Reading r;
    Reader reader;
    fault=Fault::Silent;
    for(int i=0;i<5;i++)assert(!reader.benchRead(r,true)&&!reader.locked);
    fault=Fault::SecondMissing;
    for(int i=0;i<2;i++)assert(!reader.benchRead(r,true)&&!reader.locked);
    fault=Fault::None;
    assert(reader.benchRead(r,true)&&r.tank==1299 && pinsReleased());
    Reader mixed;
    fault=Fault::SecondMissing;
    for(int i=0;i<2;i++)assert(!mixed.benchRead(r,true)&&!mixed.locked);
    fault=Fault::None;overrideF=1300;
    heat::sb::Session s;
    const char token[]="0123456789abcdef0123456789abcdef";
    s.receive(1300,token,tick,true);
    sink={};
    assert(mixed.setback(s,sink,r)&&!s.attempted&&!strcmp(s.result,"Already at target"));
    fault=Fault::SecondMissing;
    assert(!mixed.benchRead(r,true)&&!mixed.locked);
    frames=writes=0;fault=Fault::LostReadback;
    s.receive(1290,token,tick,true);
    sink={};
    assert(!mixed.setback(s,sink,r)&&!strcmp(s.result,"Readback unavailable"));
    assert(writes==1 && overrideF==1290 && r.target==1300);
    fault=Fault::None;
    assert(mixed.benchRead(r,true)&&r.target==1290);
    puts("PASS PIO no phantom FC06, successful preflight resets failures, lost readback and recovery");
    Reader combined;
    writes=0;
    fault=Fault::SecondMissing;
    for(int i=0;i<2;i++)assert(!combined.benchRead(r,true)&&!combined.locked);
    // No base scan when product lookup fails. Leave the streak unchanged.
    fault=Fault::Silent;
    s.receive(1280,token,tick,true);
    sink={};
    assert(!combined.setback(s,sink,r)&&!combined.locked);
    fault=Fault::SecondMissing;
    s.receive(1280,token,tick,true);
    sink={};
    assert(!combined.setback(s,sink,r)&&combined.locked&&!writes);
    Reader manual;
    fault=Fault::Silent;
    for(int i=1;i<=3;i++)assert(!manual.benchRead(r,false)&&pinsReleased()&&manual.locked==(i==3));
    puts("PASS shared scan lockout across polls and preflight, silent manual requests, product failure excluded");
    for(auto f:{Fault::SecondMissing,Fault::RxOverflow,Fault::BadCrc}){
        Reader bad;
        fault=f;
        for(int i=1;i<=3;i++)assert(!bad.benchRead(r,true)&&pinsReleased()&&bad.locked==(i==3));
    }
    puts("PASS PIO set/clear deadline at 5999/6000/6040 ms, FIFO wait, lost echo, silence, partial scans, CRC and recovery");
}
