#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif
#include "../HeaterMonitor/Direct.h"
#include "../HeaterMonitor/DiscoveryStream.h"
#include "../HeaterMonitor/RawQueue.h"
#include <cassert>
#include <string>
#include <iostream>
using namespace direct;
struct Socket {
    std::string bytes,reply;
    bool partial=false,up=false,blocked=false,denied=false;
    bool open(){bytes.clear();reply.clear();return up=!denied;}
    void close(){up=false;}
    bool connected(){return up;}
    Socket &stream(){return *this;}
    int availableForWrite(){return blocked?0:2048;}
    int available(){return int(reply.size());}
    int read(){int v=uint8_t(reply.at(0));reply.erase(0,1);return v;}
    size_t write(const uint8_t *p,size_t n){
        bytes.append((const char*)p,n);
        return partial && n>100?n-1:n;
    }
};
struct Broker {
    std::string msg;
    bool publish(const char *,const char *s,bool retained){assert(!retained);msg=s;return true;}
};
int main(int argc,char **argv){
    Profile p{};
    assert(!p.valid()&&!p.fill("")&&!p.fill("x  empty")&&!p.fill("x y space here"));
    assert(p.fill("192.0.2.1 fixture fake+password==")&&p.valid());
    p.password[3]^=1;assert(!p.valid());
    heat::Reading r;
    r.regs[5]=r.regs[10]=1310;
    heat::sb::Session sb;
    uint16_t prod[]={22103,14392,12342,8257,1550,550,500,0};
    uint16_t settings[]={32767,32767,0};
    auto perm=allowed(r,sb,prod,settings);
    assert(perm.set&&!perm.clear&&perm.ceiling==1310);
    Gate delayed;
    uint32_t start=0xffffff00u;
    assert(delayed.due(start));delayed.challenge(start,1,2);
    assert(!delayed.due(start+3499)&&delayed.due(start+3500));
    delayed.echo((const uint8_t*)delayed.token,16,start+3500);
    assert(!delayed.ready(start+3500));
    Gate g;
    auto command=[&](const char *msg,int hdr=0x30,bool clear=false,uint32_t now=201u){
        return g.accept((const uint8_t*)msg,strlen(msg),clear,hdr,now,perm,1800000000000ULL);
    };
    const char *valid="1800000000000|120.0";
    const char *early="1799999999999|120.0";
    assert(!command(early) && g.last==1799999999999ULL);
    g.challenge(100,1,2);
    g.echo((const uint8_t*)"0123456789abcdef",16,150);
    assert(!g.ready(151));
    g.echo((const uint8_t*)g.token,16,200);
    assert(!command(early));
    assert(!command(valid,0x31)&&!command(valid,0x38));
    assert(command(valid)==1200&&!command(valid));
    assert(!command("1800000000001|120.07"));
    assert(!command("1800000000002|132.0"));
    assert(!command("1800000000003|0.0"));
    assert(!command("1800000000004|PRESS",0x30,true));
    assert(command("1800000000005|55")==550);
    const char *late="1800000000006|115";
    Gate expired=g;
    expired.challenge(5100,3,4);
    assert(!expired.ready(101)); // A complete millis() wrap cannot revive an old echo.
    assert(!command(late,0x30,false,5100) && g.last==1800000000006ULL);
    g.challenge(5101,3,4);
    g.echo((const uint8_t*)g.token,16,5300);
    assert(g.ready(5301) && !command(late,0x30,false,5301));
    std::cerr<<"PASS HA refusal survives echo recovery and timestamp replay, no stale echo after wrap\n";
    r.regs[10]=settings[0]=1200;
    assert(!sb.confirmed && allowed(r,sb,prod,settings).set && allowed(r,sb,prod,settings).clear);
    sb.confirmed=1150;
    perm=allowed(r,sb,prod,settings);
    assert(perm.set&&perm.clear);
    assert(command("1800000000007|130.1",0x30,false,5302)==1301);
    assert(command("1800000000008|PRESS",0x30,true,5303)==heat::sb::Clear);
    r.regs[7]=1;assert(!allowed(r,sb,prod,settings).clear);
    r.regs[7]=0;r.regs[5]=1300;assert(allowed(r,sb,prod,settings).ceiling==1300);
    r.regs[5]=1190;assert(!allowed(r,sb,prod,settings).set);
    r.regs[5]=1310;settings[0]=1290;assert(!allowed(r,sb,prod,settings).clear);
    settings[0]=r.regs[10]=1310;assert(allowed(r,sb,prod,settings).clear);
    settings[0]=heat::sb::Clear;assert(!allowed(r,sb,prod,settings).clear);
    g={};assert(!g.ready(100));
    heat::RawQueue q; q.begin(1111,2222);heat::Diagnostics diag;diag.begin(0,0);diag.seq=1;
    q.add(diag,1000);Broker b;assert(q.flushOne(b,"x",2000));
    q.brokerEcho((const uint8_t*)"{}",2);assert(q.pending()==1);
    const auto first=b.msg;
    assert(q.flushOne(b,"x",3502000));
    q.brokerEcho((const uint8_t*)first.data(),first.size());
    assert(!q.pending() && first==b.msg);
    diag.begin(0,0);diag.seq=2;q.add(diag,3600000);
    assert(q.flushOne(b,"x",3601000));
    q.brokerEcho((const uint8_t*)first.data(),first.size());assert(q.pending()==1);
    q.brokerEcho((const uint8_t*)b.msg.data(),b.msg.size());assert(!q.pending());
    std::cerr<<"PASS delayed raw echo and duplicate suppression\n";
    Socket s;
    const char *id="ph_0123456789ABCDEF_com", *session="00112233445566778899aabbccddeeff";
    std::string topic=std::string("homeassistant/device/")+id+"/config";
    DiscoveryJob job;
    uint32_t now=0xfffffe00u;
    auto step=[&](uint32_t dt=5,bool allow=true){
        const auto n=s.bytes.size();
        const bool sending=job.phase==DiscoveryJob::Sending;
        now+=dt;job.step(s,now,allow,topic.c_str(),id,session);
        if(sending)assert(s.bytes.size()-n<=1152);
    };
    auto upload=[&](){
        assert(job.phase==DiscoveryJob::Sending);
        for(int k=0;k<200 && job.phase==DiscoveryJob::Sending;k++)step();
        assert(job.phase==DiscoveryJob::Ack);
    };
    job.newSession(s,now);
    step(4999);assert(!s.up);
    step(1,false);assert(!s.up);
    s.denied=true;step();assert(job.failures==1 && !s.up);
    s.denied=false;step(29999);assert(!s.up);step(1);
    s.partial=true;step();assert(!s.up && job.failures==2 && !job.confirmed);
    s.partial=false;step(30000);s.blocked=true;step(9999);assert(s.up);
    step(1);assert(!s.up && job.failures==3);
    s.blocked=false;step(30000);upload();
    step(10000);assert(!s.up && !job.confirmed && job.failures==4);
    step(30000);upload();
    s.reply=std::string("\x40\x02\x00\x02",4);step();
    assert(!s.up && !job.confirmed && job.failures==5);
    step(30000);upload();
    s.reply=std::string("\x40\x02",2);step();assert(!job.confirmed);
    s.reply=std::string("\x00\x01",2);step();
    assert(!s.up && job.confirmed && job.completed==1);
    step(100000);assert(!s.up);
    job.birth(now);step(2000);step();assert(s.up);
    job.newSession(s,now);assert(!s.up && !job.confirmed);
    step(5000);upload();
    auto &bytes=s.bytes;
    assert(bytes[0]==0x33 && job.sent==bytes.size());
    unsigned i=1,n=0,bits=0;
    do { n|=(bytes.at(i)&127)<<bits;bits+=7; }while(bytes.at(i++)&128);
    assert(n==bytes.size()-i && n>65535);
    assert(((uint8_t(bytes.at(i))<<8)|uint8_t(bytes.at(i+1)))==topic.size());
    assert(bytes.substr(i+2,topic.size())==topic);
    i+=2+topic.size();
    assert(bytes[i]==0 && bytes[i+1]==1);
    if(argc==2 && std::string(argv[1])=="--wire"){
#ifdef _WIN32
        _setmode(_fileno(stdout),_O_BINARY);
#endif
        std::cout<<bytes;
    }else std::cout<<bytes.substr(i+2);
}
