#include "../HeaterMonitor/Direct.h"
#include "../HeaterMonitor/DiscoveryStream.h"
#include "../HeaterMonitor/RawQueue.h"
#include <cassert>
#include <string>
#include <iostream>
using namespace direct;
struct Socket {
    std::string bytes; bool partial=false;
    size_t write(const uint8_t *p,size_t n){
        bytes.append((const char*)p,n);
        return partial && n>100?n-1:n;
    }
};
struct Broker {
    std::string msg;
    bool publish(const char *,const char *s,bool retained){assert(!retained);msg=s;return true;}
};
int main(){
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
    Gate g;
    auto command=[&](const char *msg,int hdr=0x30,bool clear=false,uint32_t now=201u){
        return g.accept((const uint8_t*)msg,strlen(msg),clear,hdr,now,perm);
    };
    const char *valid="1234567890000|120.0";
    assert(!command(valid));
    g.challenge(100,1,2);
    g.echo((const uint8_t*)"0123456789abcdef",16,150);
    assert(!g.ready(151));
    g.echo((const uint8_t*)g.token,16,200);
    assert(!command(valid,0x31)&&!command(valid,0x38));
    assert(command(valid)==1200&&!command(valid));
    assert(!command("1234567890001|120.07"));
    assert(!command("1234567890002|132.0"));
    assert(!command("1234567890003|0.0"));
    assert(!command("1234567890004|PRESS",0x30,true));
    assert(command("1234567890005|55")==550);
    assert(!command("1234567890006|115",0x30,false,5100));
    r.regs[10]=settings[0]=1200;
    assert(!sb.confirmed && allowed(r,sb,prod,settings).set && allowed(r,sb,prod,settings).clear);
    sb.confirmed=1150;
    perm=allowed(r,sb,prod,settings);
    assert(perm.set&&perm.clear);
    assert(command("1234567890007|130.1")==1301);
    assert(command("1234567890008|PRESS",0x30,true)==heat::sb::Clear);
    r.regs[7]=1;assert(!allowed(r,sb,prod,settings).clear);
    r.regs[7]=0;r.regs[5]=1300;assert(allowed(r,sb,prod,settings).ceiling==1300);
    r.regs[5]=1190;assert(!allowed(r,sb,prod,settings).set);
    r.regs[5]=1310;settings[0]=1290;assert(!allowed(r,sb,prod,settings).clear);
    settings[0]=r.regs[10]=1310;assert(allowed(r,sb,prod,settings).clear);
    settings[0]=heat::sb::Clear;assert(!allowed(r,sb,prod,settings).clear);
    g={};assert(!g.ready(100));
    heat::RawQueue q; q.begin(1111,2222);heat::Diagnostics diag;diag.begin(0,0);
    q.add(diag,1000);Broker b;assert(q.flushOne(b,"x",2000,true));
    q.brokerEcho((const uint8_t*)"{}",2);assert(q.pending()==1);
    q.brokerEcho((const uint8_t*)b.msg.data(),b.msg.size());assert(!q.pending());
    Socket s;
    const char *id="ph_0123456789ABCDEF_com", *session="00112233445566778899aabbccddeeff";
    std::string topic=std::string("homeassistant/device/")+id+"/config";
    s.partial=true;assert(!sendDiscovery(s,topic.c_str(),id,session));
    s={};assert(sendDiscovery(s,topic.c_str(),id,session));
    auto &bytes=s.bytes;
    assert(bytes[0]==0x31);
    unsigned i=1,n=0,bits=0;
    do { n|=(bytes.at(i)&127)<<bits;bits+=7; }while(bytes.at(i++)&128);
    assert(n==bytes.size()-i && n>65535);
    assert(((uint8_t(bytes.at(i))<<8)|uint8_t(bytes.at(i+1)))==topic.size());
    assert(bytes.substr(i+2,topic.size())==topic);
    std::cout<<bytes.substr(i+2+topic.size());
}
