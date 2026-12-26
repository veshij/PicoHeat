#include "../HeaterMonitor/Direct.h"
#include <cassert>
using namespace heat;
struct Fake {
    unsigned calls=0;
    uint16_t drive=0,settingsFault=0;
    uint32_t nowMs=1000;
    uint16_t dial=1310,low=800,high=1400,overrideF=sb::Clear;
    unsigned failAfter=0;
    bool other=false,failEcho=false,ignore=false,failRead=false,fault=false,lag=false;
    bool product(uint16_t *w){
        const char *id=other?"WV8840C ":"WV8860A ";
        for(int i=0;i<4;i++)w[i]=id[i*2]+256*id[i*2+1];
        w[5]=low;w[4]=high;return true;
    }
    bool settings(uint16_t *w){
        w[0]=overrideF;w[1]=sb::Clear;w[2]=settingsFault;
        return !(calls>=failAfter && failRead);
    }
    bool live(Reading &r){
        r.regs[6]=drive;
        r.problems=r.regs[7]=fault;r.regs[5]=dial;r.regs[10]=overrideF==sb::Clear||lag?dial:overrideF;return true;
    }
    const char *error="Expired";
    bool writeOnce(sb::Session &request){
        if(!request.beginWrite(nowMs))return false;
        const unsigned v=request.requested;
        ++calls;
        uint8_t q[8];sb::makeWrite(q,v);
        assert(q[0]==127&&q[1]==6&&q[2]==1&&q[3]==0&&be16(q+4)==v&&!crc(q,8));
        if(!ignore)overrideF=v;
        return !failEcho;
    }
};
const char token[]="0123456789abcdef0123456789abcdef";
void run(sb::Session &s,Fake &f,unsigned v,bool permit=true){
    s.receive(v,token,900,permit);
    auto prior=f.calls;
    s.execute(f);s.execute(f);
    assert(f.calls-prior<=1 && !s.pending);
}
int main(){
    assert(sb::parse((const uint8_t*)"S1155",5)==1155);
    assert(sb::parse((const uint8_t*)"C0000",5)==sb::Clear);
    const char *bad[]={"S1000x","C0001","-1000","S0010","S9999","20000","Sx100"};
    for(auto x:bad)assert(!sb::parse((const uint8_t*)x,strlen(x)));
    // Cached HA permissions and a new bus read must reject the same invalid states.
    for(int i=0;i<7;i++){
        Fake b;b.overrideF=1200;
        switch(i){
            case 0:b.other=true;break;
            case 1:b.low=b.high;break;
            case 2:b.drive=1;break;
            case 3:b.fault=true;break;
            case 4:b.settingsFault=1;break;
            case 5:b.lag=true;break;
            case 6:b.dial=1100;break;
        }
        sb::Session test;
        uint16_t product[8]={},settings[3]={};
        Reading reading;
        assert(b.product(product)&&b.settings(settings)&&b.live(reading));
        const auto permit=direct::allowed(reading,test,product,settings);
        assert(!permit.set&&!permit.clear);
        run(test,b,1000);run(test,b,sb::Clear);
        assert(!b.calls && !test.attempted);
    }
    puts("PASS shared HA and fresh Setback validation rejects seven invalid snapshots");
    sb::Session s;Fake f;
    run(s,f,1000,false);run(s,f,799);run(s,f,1310);run(s,f,1500);run(s,f,sb::Clear);
    f.fault=true;run(s,f,1000);f.fault=false;
    f.other=true;run(s,f,1000);f.other=false;
    f.nowMs=70000;run(s,f,1000);f.nowMs=1000;
    f.low=1500;run(s,f,1000);f.low=800;
    f.overrideF=1200;f.lag=true;run(s,f,1100);run(s,f,sb::Clear);f.overrideF=sb::Clear;f.lag=false;
    run(s,f,sb::Clear);assert(!s.attempted&&!strcmp(s.result,"Already clear"));
    assert(!f.calls);
    run(s,f,1100);assert(f.calls==1&&s.confirmed==1100&&!strcmp(s.result,"Verified"));
    run(s,f,1000,false);run(s,f,1311);assert(f.calls==1);
    f.dial=1090;run(s,f,sb::Clear);assert(f.calls==1);f.dial=1310;
    run(s,f,sb::Clear);assert(f.calls==2&&!s.confirmed&&!strcmp(s.result,"Verified"));
    f.ignore=true;run(s,f,1100);assert(f.calls==3&&!strcmp(s.result,"Readback mismatch"));
    f.ignore=false;f.failEcho=true;run(s,f,1100);assert(f.calls==4&&!strcmp(s.result,"Readback only"));
    f.failEcho=false;f.failRead=true;
    run(s,f,sb::Clear);assert(f.calls==4&&!strcmp(s.result,"No settings"));
    f.failAfter=5;run(s,f,sb::Clear);assert(f.calls==5&&!strcmp(s.result,"Readback unavailable"));
    f.failRead=false;f.lag=true;run(s,f,1150);assert(f.calls==6&&!strcmp(s.result,"Target unconfirmed"));
    s.receive(1000,token,0xffffff00u,true);s.cancel();s.execute(f);assert(f.calls==6);
    s.receive(1000,token,0xffffff00u,true);f.nowMs=6200;f.lag=false;s.execute(f);
    assert(!strcmp(s.result,"Expired")&&!s.pending&&f.calls==6);
    char buf[420];s.describe(buf,sizeof(buf),"");puts(buf);
    {
        Fake board;
        board.low=550;board.high=1550;
        sb::Session bench;
        auto expect=[&](unsigned value){
            unsigned n=board.calls;
            run(bench,board,value);
            assert(board.calls==n+1 && bench.attempted && bench.echo);
            assert(!strcmp(bench.result,"Verified") && bench.readback==int(value));
            assert(bench.effective==int(value==sb::Clear?board.dial:value));
        };
        run(bench,board,1310);
        assert(!board.calls && !bench.confirmed && !strcmp(bench.result,"Already at target"));
        expect(1300);expect(1200);expect(1300);expect(1310);
        run(bench,board,1310);
        assert(!bench.attempted && bench.readback==1310 && bench.effective==1310 && board.calls==4);
        run(bench,board,1311);run(bench,board,549);
        assert(board.calls==4 && !strcmp(bench.result,"Outside Setback range"));
        expect(550);expect(1200);
        board.fault=true;run(bench,board,1300);board.fault=false;
        board.dial=1290;run(bench,board,1300);board.dial=1310;
        sb::Session rebooted;
        run(rebooted,board,1300);
        assert(!strcmp(rebooted.result,"Verified") && board.calls==7 && rebooted.effective==1300);
        expect(sb::Clear);
        board.dial=1600;
        expect(1400);expect(1550);
        run(bench,board,1551);assert(board.calls==10 && board.overrideF==1550);
        puts("PASS 131 -> 130 -> 120 -> 130 -> 131, inclusive limits, no-op, ownership and clear");
    }
    {
        Fake b;b.low=550;b.high=1550;b.overrideF=1300;
        sb::Session boot,again;
        boot.execute(b);assert(!b.calls);
        run(boot,b,1290);assert(b.calls==1 && boot.effective==1290);
        run(again,b,sb::Clear);assert(b.calls==2 && again.effective==1310 && b.overrideF==sb::Clear);
        run(again,b,1300);assert(b.calls==3 && again.effective==1300);
        b.overrideF=1150;b.dial=1320;
        run(again,b,sb::Clear);assert(b.calls==4 && again.effective==1320);
        run(again,b,sb::Clear);assert(b.calls==4 && !again.attempted);
        puts("PASS: active 130 -> 129 -> reboot -> clear 131 -> 130, external change, duplicate clear");
    }
    puts("PASS bench Setback range, model, idle, readiness, one shot, clear, lost echo, missing readback and target");
}
