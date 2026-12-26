#include "../HeaterMonitor/Banks.h"
#include <cassert>
using namespace heat;
struct Output {
    unsigned n=0;
    bool publish(const char *topic,const char *body,bool retain){
        assert(!retain && strlen(body)<2048);
        printf("%s %s\n",topic,body);++n;return true;
    }
};
static void recovery(){
    Banks b;
    Reading r;r.problems=0;
    unsigned fails=0,unsupported=0;
    uint32_t lastFailure=0;
    // Fail the second chunk twice, return an exception on a separate bank.
    for(unsigned k=1;k<=8640;k++){
        uint32_t at=k*10000;
        r.cycle=k;b.refreshControl(at,r);
        if(!b.select(at,r))continue;
        if(b.bank()==7){
            ++unsupported;b.finish(false,"Exception",2,k,at);continue;
        }
        if(b.bank()==6 && b.base()==8 && fails<2){
            ++fails;lastFailure=at;b.finish(false,"No reply",0,k,at);continue;
        }
        if(b.bank()==6 && fails==2){
            assert(at-lastFailure>=60000 && b.base()==0);++fails;
        }
        uint8_t frame[21]={127,4,uint8_t(b.words()*2)};
        for(unsigned n=0;n<b.words();n++)frame[4+2*n]=uint8_t(fails==3?42:1);
        size_t len=3+frame[2];auto sum=crc(frame,len);frame[len]=sum;frame[len+1]=sum>>8;
        assert(b.accept(frame,len+2));b.finish(true,"OK",0,k,at);
    }
    assert(fails==3 && unsupported==1 && b.values(Problem));
    for(unsigned i=0;i<21;i++)assert(b.values(Problem)[i]==42);
    fprintf(stderr,"PASS bank 6 retry from offset zero after two lost replies, no exception loop\n");
}
static void changingDial(unsigned interval,bool productFails){
    Banks b;
    Reading r{};r.problems=0;
    unsigned settings=0,products=0;
    for(unsigned i=1;i<=360;i++){
        r.cycle=i;
        r.regs[5]=r.regs[10]=1310+(i%2);
        const auto now=i*interval;
        b.refreshControl(now,r);
        assert(b.select(now,r));
        if(b.bank()==1)++settings;
        if(b.bank()==3 && productFails){
            ++products;
            b.finish(false,"Exception",2,i,now);
            continue;
        }
        uint8_t frame[21]={127,4,uint8_t(b.words()*2)};
        unsigned n=3+frame[2],sum=crc(frame,n);
        frame[n]=sum;frame[n+1]=sum>>8;
        assert(b.accept(frame,n+2));
        b.finish(true,"OK",0,i,now);
        if(i==50 && !productFails)for(unsigned id=0;id<Regions;id++)assert(b.values(id));
    }
    for(unsigned id=Settings;id<Regions;id++)assert(b.values(id));
    if(productFails)assert(products>50 && settings>50);
    else assert(settings>180 && settings<335);
    fprintf(stderr,"PASS 360 dial changes at %u ms, %u Product failures, %u settings reads\n",interval,products,settings);
}
static void manualGap(){
    Banks b;
    Reading r{};
    r.problems=0;
    unsigned settings=0;
    uint64_t now=0;
    for(unsigned i=1;i<=100 && !b.values(Cycles);i++){
        r.cycle=i;
        if(i==4)now+=3600000;
        else if(i>=5 && i<=25)now+=70000;
        else now+=5000;
        b.refreshControl(now,r);
        assert(b.select(now,r));
        if(i==3)assert(b.bank()==4 && b.base()==72);
        if(i>=4 && i<=24 && b.bank()==1)++settings;
        uint8_t frame[21]={127,4,uint8_t(b.words()*2)};
        for(unsigned j=0;j<b.words();j++)frame[4+2*j]=i<=24?11:22;
        const unsigned n=3+frame[2],sum=crc(frame,n);
        frame[n]=sum;frame[n+1]=sum>>8;
        assert(b.accept(frame,n+2));
        b.finish(true,"OK",0,i,now);
        if(i<=24)assert(!b.values(Cycles));
    }
    assert(settings>1 && b.values(Cycles));
    for(unsigned j=0;j<24;j++)assert(b.values(Cycles)[j]==22);
    fprintf(stderr,"PASS slow manual reads yield to Settings and restart incomplete blocks\n");
}
int main(){
    manualGap();
    changingDial(10000,false);
    changingDial(40000,true);
    heat::Payload body;
    recovery();
    const int sizes[]={15,3,6,8,128,6,21,21};
    bool seen[8][128]={};
    Reading r;r.problems=0;
    Output out;const char *boot="1234567890abcdef";
    for(unsigned t=1;t<=26;t++){
        r.cycle=t;
        assert(banks.select(10000*t,r));
        uint8_t q[8];makeRead(q,banks.bank(),banks.base(),banks.words());
        assert(!crc(q,8)&&q[0]==127&&q[1]==4&&q[4]==0);
        unsigned b=q[2],a=q[3],n=q[5];
        assert(b>0&&b<8&&n>0&&n<=8&&int(a+n)<=sizes[b]);
        uint8_t p[21]={127,4,uint8_t(n*2)};
        for(unsigned i=0;i<n;i++){
            unsigned k=a+i;
            assert(!seen[b][k]);seen[b][k]=true;
            unsigned v=b*100+k;
            if(b==1&&k==0)v=32767;
            if(b==3&&k<4){
                const char s[]="WV8840C ";
                v=s[2*k]+256*s[2*k+1];
            }
            if(b==4&&k<32)v=k%2?0:0x1204;
            if(b==4&&k>=64&&k<72)v=k==64?0x030c:65535;
            if(b==4&&k>=72&&k<96)v=k==72?0:k==73?0xff00:k==95?1:65535;
            p[3+2*i]=v>>8;p[4+2*i]=v;
        }
        unsigned z=3+2*n;
        uint16_t c=crc(p,z);p[z]=c;p[z+1]=c>>8;
        assert(!banks.accept(p,z+1));
        p[3]^=1;assert(!banks.accept(p,z+2));p[3]^=1;
        assert(banks.accept(p,z+2));
        banks.finish(true,"OK",0,t,t*10000);
        assert(banks.publishOne(out,body,"test",boot,t*10000+1));
        if(t==3||t==4)assert(out.n==2);
    }
    assert(out.n==Regions);
    for(int b=1;b<8;b++)for(int k=0;k<sizes[b];k++)assert(seen[b][k]);
    assert(!banks.select(309999,r));
    assert(banks.select(310000,r)&&banks.base()==72);
    banks.finish(false,"No reply",0,31,310000);
    assert(banks.select(320000,r)&&banks.base()==72);
    banks.finish(false,"No reply",0,32,320000);
    assert(!banks.select(330000,r));
    char s[2048];assert(banks.format(Cycles,boot,330000,s,sizeof(s)));
    assert(strstr(s,"\"ok\":false") && !strstr(s,"words"));
    r.problems=1;
    assert(banks.select(340000,r)&&banks.base()==0&&banks.bank()==4);
    banks.finish(false,"Exception",2,34,340000);
    assert(banks.select(350000,r)&&banks.base()==64);
    banks.finish(false,"Exception",2,35,350000);
    assert(!banks.select(360000,r));
    assert(!banks.format(Major,boot,360000,s,10));
    r.regs[5]=1310;r.regs[10]=1300;
    banks.refreshControl(360000,r);
    assert(banks.select(360000,r)&&banks.bank()==1);
    banks.finish(false,"Exception",2,36,360000);
    banks.refreshControl(370000,r);assert(!banks.select(370000,r));
    banks.refreshControl(390000,r);assert(banks.select(390000,r)&&banks.bank()==1);
    assert(banks.format(Major,boot,360000,s,sizeof(s))&&strstr(s,"\"exception\":2"));
}
