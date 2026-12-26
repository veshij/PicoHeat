#include <cstdint>
#include <cassert>
#include <cstdio>
static uint32_t tick=0;
uint32_t millis(){return tick;}
#include "../HeaterMonitor/Remote.h"
#include "../HeaterMonitor/LocalPoll.h"
#include "../HeaterMonitor/Direct.h"

static void storage(){
    const char *key="000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    heat::Config wifi{};
    strcpy(wifi.ssid,"bench");
    direct::Profile broker{};
    assert(broker.fill("192.0.2.10 example fixture"));
    Remote r;
    heat::LocalPoll timer;
    // Simulate a power cycle after each interrupted write. No retries or
    // preference saves may overwrite a partially committed profile.
    auto reboot=[](){EEPROM.reboot();heat::profileFault=false;};
    auto blocked=[&](){
        assert(heat::profileFault);
        auto n=EEPROM.writes;
        assert(!timer.save(EEPROM,false));
        assert(!r.provision(key));
        assert(!heat::saveRecord<0>(EEPROM,wifi));
        assert(!heat::saveRecord<direct::Profile::slot>(EEPROM,broker));
        assert(EEPROM.writes==n);
    };
    EEPROM.skip=true;
    assert(!r.provision(key) && !r.isPaired());blocked();reboot();
    assert(!heat::saveRecord<0>(EEPROM,wifi));blocked();reboot();
    assert(!heat::saveRecord<direct::Profile::slot>(EEPROM,broker));blocked();reboot();
    for(auto b:EEPROM.ram)assert(!b);
    EEPROM.skip=false;
    EEPROM.damage=true;
    assert(!heat::saveRecord<0>(EEPROM,wifi));blocked();reboot();
    assert(!r.provision(key) && !r.isPaired());blocked();reboot();
    r.begin();assert(r.isPaired());
    assert(!heat::saveRecord<direct::Profile::slot>(EEPROM,broker));
    direct::Profile cached{};
    EEPROM.get(direct::Profile::slot,cached);
    assert(!cached.valid());
    blocked();reboot();
    EEPROM.damage=false;
    Remote after;
    after.begin();
    assert(after.isPaired());
    direct::Profile stored{};
    EEPROM.get(direct::Profile::slot,stored);
    assert(stored.valid() && !strcmp(stored.host,"192.0.2.10"));
    heat::Config cfg{};
    EEPROM.get(0,cfg);
    assert(!strcmp(cfg.ssid,"bench"));
}

int main(){
    storage();
    Remote r;
    char buf[1280];
    const PollStatus state{true,true,false,0,0,true};
    assert(r.describe(buf,sizeof(buf),state));
    const size_t written=strlen(buf);
    assert(written && buf[written-1]=='}');
    assert(r.describe(buf,written+1,state));
    assert(!r.describe(buf,written,state));
    assert(!r.describe(buf,1,state));
    assert(!r.describe(buf,0,state));
    auto report=[&](){
        assert(r.describe(buf,sizeof(buf),{true,true,false,0,0,true}));
        assert(r.describeSetback(buf,512,false));
        puts(buf);
    };
    assert(!r.describeSetback(buf,512,false));
    assert(r.provision("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"));
    report();
    uint8_t frames[4][101];
    assert(fread(frames,1,sizeof(frames),stdin)==sizeof(frames));
    auto send=[&](int i){r.receive(frames[i],101,true,true);};
    uint8_t controls[3][97];
    assert(fread(controls,1,sizeof(controls),stdin)==sizeof(controls));
    auto stopped=r;
    stopped.stop("USB stop");
    stopped.receive(frames[0],101,true,true);
    for(auto &msg:controls)stopped.receive(msg,sizeof(msg),true);
    assert(!stopped.setback.pending && !stopped.running() && !stopped.takeControl());
    for(int i=0;i<3;++i){
        auto queued=r;
        queued.receive(controls[i],97,true);
        if(i==1)assert(queued.running());
        auto disconnected=queued;
        disconnected.resetConnection();
        assert(!disconnected.running() && disconnected.takeControl()==(i==2?'0':0));
        queued.stop("USB stop");
        assert(!queued.running() && !queued.takeControl());
    }
    frames[0][1]^=1;send(0);assert(!r.setback.pending);frames[0][1]^=1;
    r.receive(frames[0],101,true,false);assert(!r.setback.pending);
    send(0);assert(r.setback.pending==1100);
    r.stop("USB stop");send(0);assert(!r.setback.pending);
    report();
    send(1);assert(r.setback.pending==1100);
    r.resetConnection();report();
    send(1);assert(!r.setback.pending);
    send(2);assert(r.setback.pending==heat::sb::Clear);
    r.resetConnection();assert(!r.setback.pending);report();
    tick=10001;send(3);assert(!r.setback.pending);
    r.setback.pending=1200;
    r.restrictToReads();
    assert(!r.setback.pending);
    for(int i=0;i<2;i++){
        r.resetConnection();
        assert(r.describe(buf,sizeof(buf),state) && !r.canSetback());
        assert(r.describeSetback(buf,512,false) && strstr(buf,"\"challenge\":\"\""));
        uint8_t signedFrame[101];
        assert(fread(signedFrame,1,101,stdin)==101);
        r.receive(signedFrame,101,true,true);
        assert(!r.setback.pending && !strcmp(r.setback.result,"Unavailable"));
        assert(!memcmp(r.setback.ticket,signedFrame+5,32));
    }
}
