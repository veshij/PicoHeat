#include "../HeaterMonitor/HistoryLink.h"
static unsigned millis(){return 0;}
#include "../HeaterMonitor/MqttInput.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif
using namespace history;
struct Disk {
    std::vector<uint8_t> bytes;
    bool partial=false,wrong=false;
    unsigned erases=0,writes=0;
    Disk(unsigned sectors=3):bytes(4096*sectors,0xff){}
    bool ready(){return !wrong;}
    uint8_t *at(unsigned pos){assert(pos<bytes.size()/256);return bytes.data()+pos*256;}
    bool program(unsigned pos,const Page *data){
        assert(blank(at(pos)));
        ++writes;memcpy(at(pos),data,partial?125:256);return !partial;
    }
    bool erase(unsigned s){assert(s<bytes.size()/4096);++erases;memset(at(s*16),255,4096);return true;}
};
struct Socket {
    bool partial=false;
    std::string wire;
    size_t write(const uint8_t *p,size_t n){wire.assign((const char*)p,n);return partial?n-1:n;}
};
template<class J> void add(J &j,unsigned start,unsigned n){
    heat::Reading r{};
    for(unsigned i=start;i<start+n;i++){
        r.cycle=i;
        for(unsigned k=0;k<15;k++)r.regs[k]=uint16_t(i+k);
        r.regs[3]=1346;r.regs[5]=1310;r.regs[10]=1200;
        j.add(r,i*10);
    }
}
using Test=Journal<Disk,3>;
int main(int argc,char **argv){
    Disk d;Test j(d);assert(j.begin(1,2));Page p{};
    j.clock(10,1800000010);
    add(j,1,5);assert(!j.pending && j.buffered()==5 && !d.writes);
    add(j,6,1);assert(j.pending==6 && !j.buffered() && d.writes==1);
    assert(j.peek(p)&&p.epoch==1800000000 && p.cycle[5]==6 && p.uptime[3]==40);
    const auto savedBytes=d.bytes;
    Test offline(d);
    assert(offline.begin(3,4,false)&&!offline.active()&&offline.stored==6&&offline.next()==2);
    assert(offline.read(1,p)&&p.cycle[5]==6&&!offline.acknowledge(1));
    add(offline,7,6);offline.flush();assert(d.bytes==savedBytes&&!offline.peek(p));
    Socket s;Uploader u;
    const char *topic="picoheat/simulator/history";
    assert(u.pump(j,s,topic,500) && u.waiting && s.wire[0]==0x32);
    if(argc==2 && std::string(argv[1])=="--wire"){
#ifdef _WIN32
        _setmode(_fileno(stdout),_O_BINARY);
        _setmode(_fileno(stdin),_O_BINARY);
#endif
        fwrite(s.wire.data(),1,s.wire.size(),stdout);fflush(stdout);
        uint8_t ack[4];
        const auto count=fread(ack,1,sizeof(ack),stdin);
        u.received(j,mqttPuback(ack,count));
        return j.pending==0?0:2;
    }
    puts("PASS read-only USB recovery without network profile");
    uint8_t ack[]={64,2,128,2,0};
    assert(!mqttPuback(ack,3)&&!mqttPuback(ack,5));
    u.received(j,mqttPuback(ack,4));assert(j.pending==6&&u.waiting);
    assert(u.pump(j,s,topic,12500) && j.pending==6 && u.timeouts==1);
    const unsigned old=u.packet;
    assert(u.pump(j,s,topic,72499)&&u.packet==old&&u.timeouts==1);
    assert(!u.pump(j,s,topic,72500)); // broker session must retire
    u.reconnect();s.partial=true;
    assert(!u.pump(j,s,topic,73000) && !u.waiting && j.pending==6);
    s.partial=false;u.reconnect();
    assert(u.pump(j,s,topic,192999)&&!u.waiting);
    assert(u.pump(j,s,topic,193000)&&u.waiting);
    u.received(j,old);assert(u.waiting&&j.pending==6);
    assert(u.pump(j,s,topic,205000)&&u.timeouts==2&&u.waiting);
    ack[2]=u.packet>>8;ack[3]=u.packet&255;
    u.received(j,mqttPuback(ack,4));u.received(j,mqttPuback(ack,4));
    assert(!j.pending && j.acked==6 && j.stored==6);
    assert(!u.backoff&&!u.delayed&&!u.waiting); // late matching ACK
    // Connection loss during a grace period must not reset backoff, even at rollover.
    Disk other;Test stalled(other);assert(stalled.begin(4,5));add(stalled,1,6);
    Uploader retry;
    uint32_t clock=0xffffc000u;
    for(unsigned delay:{60000u,120000u,240000u,480000u,900000u,900000u}){
        assert(retry.pump(stalled,s,topic,clock)&&retry.waiting);
        clock+=12000;
        assert(retry.pump(stalled,s,topic,clock)&&retry.backoff==delay);
        retry.reconnect();retry.received(stalled,retry.packet);
        clock+=delay;
        assert(retry.pump(stalled,s,topic,clock-1)&&!retry.waiting&&stalled.pending==6);
    }
    puts("PASS delayed history ACK, retry cap, reconnect, timer wrap, torn sector USB recovery");
    add(j,7,1);j.service(129);assert(j.buffered()==1);
    j.service(130);assert(j.pending==1 && j.peek(p)&&p.count==1);
    Test reboot(d);assert(reboot.begin(3,4)&&reboot.pending==7&&reboot.first()==1);
    assert(reboot.peek(p)&&p.hi==1&&p.lo==2&&reboot.origin(p)==1800000000);
    add(reboot,8,13*6);
    assert(reboot.pending==85 && reboot.next()==16);
    for(unsigned i=1;i<=15;i++)assert(reboot.acknowledge(i));
    assert(!reboot.pending && d.writes==16 && !d.erases);
    Test saved(d);assert(saved.begin(5,6) && !saved.pending && saved.stored==85);
    add(saved,86,6);assert(saved.peek(p)&&!saved.origin(p));
    saved.clock(920,1800000920);assert(saved.origin(p)==1800000000);
    d.partial=true;add(saved,92,6);assert(!saved.active()&&saved.errors==1);
    d.partial=false;Test recovered(d);
    assert(recovered.begin(7,8) && recovered.pending==6 && recovered.bad==1 && recovered.next()==18);
    recovered.clock(15,1800000015);assert(recovered.peek(p)&&!recovered.origin(p));
    char b[1400];assert(format(p,0,b,sizeof(b))&&strstr(b,"\"utc\":null"));
    assert(!format(p,0,b,15));
    add(recovered,98,6);assert(recovered.acknowledge(16)&&recovered.first()==18);
    assert(recovered.peek(p)&&p.cycle[0]==98);
    Disk corrupt;Test a(corrupt);assert(a.begin(1,2));add(a,1,12);corrupt.at(0)[44]^=1;
    Test c(corrupt);assert(c.begin(4,5)&&c.bad==1&&c.pending==6&&c.peek(p)&&p.seq==2);
    Disk torn;Test before(torn);assert(before.begin(1,2));add(before,1,90);
    memcpy(torn.at(16),torn.at(0),2); // power cut before the full magic
    const auto original=torn.bytes;
    Test safe(torn);assert(!safe.begin(1,3)&&!safe.active());
    assert(safe.read(1,p)&&p.seq==1&&safe.read(15,p)&&p.seq==15);
    assert(!safe.read(16,p)&&!safe.peek(p)&&!safe.acknowledge(1));
    add(safe,91,6);assert(torn.bytes==original && !torn.erases);
    Disk alien;alien.at(1)[1]=1;Test f(alien);assert(!f.begin(0,0)&&!alien.erases);
    Disk layout;layout.wrong=true;Test g(layout);assert(!g.begin(0,0)&&!layout.writes);
    Disk wrap;Test w(wrap);assert(w.begin(8,9));add(w,1,270);
    assert(w.pending==270&&w.peek(p)&&p.seq==1);
    Uploader flight;assert(flight.pump(w,s,topic,1000));
    add(w,271,6);assert(w.overwritten==90 && w.first()==16&&w.pending==186&&wrap.erases==1);
    flight.received(w,flight.packet);assert(w.pending==186);
    add(w,277,264);
    Test resume(wrap);assert(resume.begin(3,2)&&resume.first()==46&&resume.pending==270);
    for(unsigned n=46;n<=90;n++){
        assert(resume.peek(p)&&p.seq==n&&p.cycle[0]==1+(n-1)*6);
        assert(resume.acknowledge(n));
    }
    Test done(wrap);assert(done.begin(99,100)&&done.stored==270&&!done.pending);
    Disk full(768);Journal<Disk> prod(full);assert(prod.begin(0xdead,0xbeef));
    add(prod,1,69120);assert(prod.stored==69120&&prod.pending==69120);
    Journal<Disk> restart(full);assert(restart.begin(1,1)&&restart.pending==69120);
    add(restart,69121,6);assert(restart.first()==16&&restart.overwritten==90);
    puts("PASS 3 MiB ring, 69120 samples, rotation, clock, CRC, power cut, checkpoint, QoS 1, stale ACK, timeout, short write");
}
