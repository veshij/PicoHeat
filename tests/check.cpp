#include "../HeaterMonitor/Telemetry.h"
#include "../HeaterMonitor/Diagnostics.h"
#include "../HeaterMonitor/RawQueue.h"
#include "../HeaterMonitor/Display.h"
#include "../HeaterMonitor/LocalPoll.h"
#include "mocks/EEPROM.h"
#include <cassert>
#include <iostream>
#include <string>
using namespace heat;
struct FakeClient {
    std::string last;
    bool publish(const char*,const char *body,bool retain){
        assert(!retain);last=body;return true;
    }
};
int main(int argc,char**argv){
    const bool exportFrames=argc>1&&std::string(argv[1])=="--frames";
    auto &store=EEPROM;
    store.put(LocalPoll::slot,LocalPoll::autoMark);
    assert(store.commit());
    store.writes=0;
    LocalPoll paused;
    paused.boot(store,false,100);
    assert(paused.saved&&!paused.enabled);
    assert(paused.save(store,false)&&!paused.saved&&store.writes==1);
    LocalPoll fixed;
    fixed.boot(store,true,500);
    assert(!fixed.saved&&!fixed.enabled&&fixed.save(store,false)&&store.writes==1);
    store.ok=false;assert(!fixed.save(store,true)&&!fixed.saved&&!store.ram[416]);
    store.ok=true;assert(fixed.save(store,true));
    LocalPoll restored;restored.boot(store,true,700);
    assert(restored.enabled&&restored.saved&&!restored.due(3199)&&restored.due(3200));
    restored.set(false,800);
    store.skip=true;
    assert(!restored.save(store,false)&&restored.saved&&!restored.enabled);
    store.skip=false;store.damage=true;
    assert(!restored.save(store,false)&&!restored.saved);
    // The marker changed but a neighboring byte failed. A same-value retry must write.
    auto n=store.writes;
    assert(!restored.save(store,false)&&store.writes==n+1);
    store.damage=false;
    assert(restored.save(store,false)&&store.writes==n+2);
    store.damage=true;
    assert(!restored.save(store,true)&&restored.saved&&!restored.enabled);
    store.damage=false;
    assert(restored.save(store,false)&&!restored.saved);
    store.reboot();
    LocalPoll restarted;
    restarted.boot(store,true,0);
    assert(!restarted.saved&&!restarted.enabled);
    n=store.writes;
    assert(restarted.save(store,false)&&store.writes==n);
    LocalPoll timer;
    assert(!timer.due(23000));
    timer.set(true,0xfffffe00u,true);
    assert(!timer.due(1987)&&timer.due(1988));
    timer.started(1988);
    assert(!timer.due(11987)&&timer.due(11988));
    timer.started(21000);
    timer.started(25000); // remote scan resets the next deadline
    assert(!timer.due(31000)&&timer.due(35000));
    assert(timer.allowReconnect(30000)&&!timer.allowReconnect(33700));
    assert(timer.allowHandshake(28200)&&!timer.allowHandshake(28800));
    timer.set(false,36000);
    assert(timer.allowHandshake(50000));
    assert(!timer.due(99999)&&timer.allowReconnect(99999));
    timer.set(true,100000);
    assert(timer.due(100000));
    assert(LocalPoll::fresh(110000,100000)&&!LocalPoll::fresh(112501,100000));
    RawQueue queue;
    FakeClient client;
    queue.begin(0x11223344,0x55667788);
    Diagnostics d;
    d.begin(0,0);d.seq=1;d.capture(0xff,100);d.result="No reply";
    queue.add(d,10000);
    assert(queue.flushOne(client,"raw",11000));
    assert(client.last.find("\"hex\":\"FF\"")!=std::string::npos);
    client.last.clear();
    queue.brokerEcho((const uint8_t*)"1122334455667788:2",18);
    queue.flushOne(client,"raw",12000);assert(client.last.empty());
    queue.reconnect();queue.flushOne(client,"raw",13000);
    assert(client.last.find("\"age_ms\":3")!=std::string::npos);
    queue.brokerEcho((const uint8_t*)client.last.data(),client.last.size());
    client.last.clear();queue.flushOne(client,"raw",6000000);assert(client.last.empty());
    for(int i=0;i<65;i++){d.begin(0,0);d.seq=i+2;queue.add(d,100);}
    queue.flushOne(client,"raw",6000000);
    assert(client.last.find("\"dropped\":1")!=std::string::npos);
    assert(client.last.find("\"seq\":3")!=std::string::npos);
    assert(queue.pending()==64&&queue.dropped()==1);
    Diagnostics capture;
    capture.begin(0,2);capture.seq=42;
    for(int i=0;i<260;++i)capture.capture(uint8_t(i),2700+i);
    assert(capture.firstUs==2700 && capture.total==260);
    char out[864];
    JsonBuffer full{out,sizeof(out)};
    capture.append(full);
    assert(full.left);
    char small[8];
    JsonBuffer limited{small,sizeof(small)};
    capture.append(limited);
    assert(!limited.left);
    const char *hex=strstr(out,"\"hex\":\"");
    assert(hex && !strncmp(hex+7,"000102",6));
    assert(!strcmp(hex+7+508,"FEFF\"}"));
    assert(strstr(out,"\"truncated\":1") && out[strlen(out)-1]=='}');
    capture.begin(1,0);
    full={out,sizeof(out)};
    capture.append(full);
    assert(full.left);
    assert(capture.seq==0 && !capture.total && capture.firstUs==-1);
    assert(strstr(out,"\"hex\":\"\"}"));
    assert(crc((const uint8_t*)"123456789",9)==0x4b37);
    Config c{};std::string wire;
    std::cin>>wire;
    assert(parseConfig(wire.c_str(),c));
    assert(c.port==1883 && !c.autostart);
    assert(strcmp(c.pass,"hello")==0 && !strcmp(c.ssid,"Test lan"));
    wire[50]=(wire[50]=='0'?'a':'0');assert(!parseConfig(wire.c_str(),c));
    assert(!parseConfig("bad",c));
    Stats s;
    s.sample(100,true,true);s.sample(2100,true,false);
    assert(s.starts==0&&s.runtime==2000);
    s.sample(2200,true,true);s.sample(4200,true,true);s.sample(4400,false,false);
    s.sample(8900,true,true);s.sample(8900+20000,true,false);
    assert(s.starts==1&&s.runtime==4000);
    s=Stats{};s.sample(0xfffffff0,true,true);s.sample(84,true,true);assert(s.runtime==100);
    uint8_t q[8];
    makeRead(q,0,base(Part::First),words(Part::First));
    assert(q[0]==127&&q[1]==4&&q[2]==0&&q[3]==0&&q[4]==0&&q[5]==8&&crc(q,8)==0);
    makeRead(q,0,base(Part::Second),words(Part::Second));
    assert(q[0]==127&&q[1]==4&&q[2]==0&&q[3]==8&&q[4]==0&&q[5]==7&&crc(q,8)==0);
    uint16_t expect[]={1024,2000,1260,1270,604,1380,7967,0,0,1263,1380,40,1250,30,0};
    uint8_t a0[21]={},a8[19]={};
    auto seal=[&](uint8_t *buf,Part part){
        unsigned len=length(part);
        buf[0]=127;buf[1]=4;buf[2]=words(part)*2;
        for(unsigned i=0;i<words(part);i++){
            uint16_t word=expect[base(part)+i];
            buf[3+2*i]=word>>8;buf[4+2*i]=word;
        }
        auto value=crc(buf,len-2);buf[len-2]=value;buf[len-1]=value>>8;
    };
    auto sample=[&](Reading &reading){
        seal(a0,Part::First);seal(a8,Part::Second);
        Scan scan;
        return scan.accept(a0,sizeof(a0),Part::First)&&scan.accept(a8,sizeof(a8),Part::Second)&&scan.commit(reading,99);
    };
    Reading r;
    assert(sample(r)&&r.cycle==99&&r.heat&&r.tank==1270&&r.target==1380);
    assert(!memcmp(r.regs,expect,sizeof(expect)));
    Scan bad;
    assert(!bad.accept(a8,19,Part::Second));
    assert(!bad.accept(a0,20,Part::First));
    a0[3]^=8;assert(!bad.accept(a0,21,Part::First));a0[3]^=8;
    assert(bad.accept(a0,21,Part::First));
    assert(!bad.accept(a0,21,Part::First));
    assert(!bad.accept(a0,21,Part::Second));
    a8[7]^=4;assert(!bad.accept(a8,19,Part::Second));
    assert(!bad.commit(r,100)&&r.cycle==99);
    expect[3]=65535;assert(!sample(r)&&r.tank==1270);
    char body[2048];
    expect[3]=1188;expect[5]=0;expect[10]=1;expect[12]=65535;expect[6]=0x1f00;
    expect[0]=4025;expect[1]=200;expect[7]=0xffff;expect[4]=uint16_t(-13);
    assert(sample(r)&&!r.heat&&r.target==-1&&r.problems==65535);
    assert(!payload(body,20,s,r));
    assert(payload(body,sizeof(body),s,r)>0);
    std::cout<<body<<'\n';
    expect[3]=1270;expect[5]=1380;expect[10]=1380;expect[12]=1250;expect[6]=0x1f1f;
    expect[0]=1024;expect[1]=2000;expect[7]=0;expect[4]=604;
    assert(sample(r));s.heating=r.heat;
    assert(payload(body,sizeof(body),s,r)>0);
    std::cout<<body<<'\n';
    assert(!strcmp(sensor(4024),"VALID")&&!strcmp(sensor(201),"VALID"));
    assert(!strcmp(sensor(4026),"INVALID"));
    if(exportFrames){
        RawQueue q15;FakeClient c15;Diagnostics d15;
        q15.begin(0xaaaabbbb,0xccccdddd);
        for(Part part:{Part::First,Part::Second}){
            d15.begin(0,0);d15.seq=part==Part::First?1:2;
            d15.cycle=r.cycle;d15.base=base(part);d15.words=words(part);
            auto src=part==Part::First?a0:a8;
            for(unsigned i=0;i<length(part);++i)d15.capture(src[i],100000+i*4100);
            d15.durationUs=190000;d15.result="OK";
            q15.add(d15,1000000+1000000*d15.seq);
        }
        assert(q15.flushOne(c15,"raw",3100000));std::cout<<c15.last<<'\n';
        q15.brokerEcho((const uint8_t*)c15.last.data(),c15.last.size());
        assert(q15.flushOne(c15,"raw",3200000));std::cout<<c15.last<<'\n';
    }
    for(unsigned i=0;i<16;++i){
        Reading x;expect[7]=1u<<i;assert(sample(x));
        assert(payload(body,sizeof(body),s,x)>0);
        for(unsigned j=0;j<16;++j){
            std::string key=std::string("\"")+faultKeys[j]+"\":\""+(i==j?"ON":"OFF")+"\"";
            assert(strstr(body,key.c_str()));
        }
    }
    char a[17],b[17];
    lcdReading(r,true,"MQ",a,b);
    assert(!strcmp(a,"T:127.0 S:138.0F") && !strcmp(b,"Burner ON     MQ"));
    lcdReading(r,false,"MQ",a,b);
    assert(!strcmp(b,"Last burner ON  "));
    r.heat=false;r.tank=995;r.target=-1;r.problems=0xabcd;
    lcdReading(r,true,"NET",a,b);
    assert(!strcmp(a,"T: 99.5 S: --.-F") && !strcmp(b,"Burner OFF !ABCD"));
    lcdReading(r,false,"NET",a,b);assert(!strcmp(b,"Last burner OFF!"));
    lcdReading(Reading{},false,"MQ",a,b);assert(!strcmp(a,"T: --.- S: --.-F"));
    s.valid=false;assert(!payload(body,sizeof(body),s,r));
}
