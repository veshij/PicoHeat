#include <cstdint>
#include <cassert>
#include <cstdio>
static uint32_t tick=0;
uint32_t millis(){return tick;}
#include "../HeaterMonitor/Remote.h"

int main(){
    Remote r;
    char buf[1280];
    auto report=[&](){
        r.describe(buf,sizeof(buf),false,true,true,0,0);
        assert(r.describeSetback(buf,512,false));
        puts(buf);
    };
    assert(!r.describeSetback(buf,512,false));
    assert(r.provision("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"));
    report();
    uint8_t frames[4][101];
    assert(fread(frames,1,sizeof(frames),stdin)==sizeof(frames));
    auto send=[&](int i){r.receive(frames[i],101,true,true);};
    frames[0][1]^=1;send(0);assert(!r.setback.pending);frames[0][1]^=1;
    r.receive(frames[0],101,true,false);assert(!r.setback.pending);
    send(0);assert(r.setback.pending==1100);
    r.setback.cancel();send(0);assert(!r.setback.pending);
    report();
    r.resetConnection();report();
    send(1);assert(!r.setback.pending);
    send(2);assert(r.setback.pending==heat::sb::Clear);
    r.resetConnection();assert(!r.setback.pending);report();
    tick=10001;send(3);assert(!r.setback.pending);
}
