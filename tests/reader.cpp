// Host reader fixture. No SDK, pins, USB or network.
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cassert>
#include <initializer_list>
#include "../HeaterMonitor/Monitor.h"
using uint=unsigned;
static uint32_t tick=100;
uint32_t millis(){return tick;}
uint32_t micros(){return tick*1000;}
uint64_t time_us_64(){return micros();}
void delay(uint32_t dt){tick+=dt;}
#define PICO_NO_HARDWARE 1
// RP2350 RXSTALL clears bits written as ones.
struct Flags {
    uint32_t bits=0;
    void operator=(uint32_t mask){bits&=~mask;}
    operator uint32_t()const{return bits;}
};
struct Sim { Flags fdebug; uint32_t intr[1]={}; } state;
using PIO=Sim*;
PIO pio1=&state,io_bank0_hw=&state;
enum { GPIO_IRQ_EDGE_RISE=1,GPIO_IRQ_EDGE_FALL=2,PIO_FDEBUG_RXSTALL_LSB=3, PIO_FIFO_JOIN_RX=4,PIO_FIFO_JOIN_TX=5,clk_sys=6 };
const uint heat_tx_program=0,heat_rx_program=1;
int clock_get_hz(int){return 150000000;}
unsigned heat_tx_program_get_default_config(uint){return 0;}
unsigned heat_rx_program_get_default_config(uint){return 0;}
int pio_claim_unused_sm(PIO,bool){return 1;}
bool pio_can_add_program(...){return true;}
uint pio_add_program(...){return 1;}
void sm_config_set_clkdiv(...){} void sm_config_set_out_pins(...){}
void sm_config_set_set_pins(...){} void sm_config_set_out_shift(...){}
void sm_config_set_fifo_join(...){} void sm_config_set_in_pins(...){}
void sm_config_set_in_shift(...){} void pio_sm_init(...){}
void pio_sm_set_consecutive_pindirs(...){} void pio_sm_set_pins_with_mask(...){}
void pio_gpio_init(...){} void pio_sm_set_enabled(...){}
void gpio_init(...){} void gpio_disable_pulls(...){} void gpio_acknowledge_irq(...){}
int gpio_get(unsigned){return 0;}
unsigned pio_sm_get_rx_fifo_level(...){return 0;}
enum class Fault {None,Silent,SecondMissing,BadCrc,LostEcho,LostReadback};
Fault fault=Fault::None;
uint8_t q[8],frame[21];
unsigned pos,n,idx,frames,writes,stallMs;
uint16_t overrideF;
bool pio_sm_is_tx_fifo_full(...){
    if(frames!=4 || pos || !stallMs)return false;
    --stallMs;
    return true;
}
void pio_sm_clear_fifos(...){n=pos=idx=0;}
void pio_sm_put(PIO,int,uint32_t v){
    assert(pos<8);
    q[pos++]=v>>1;
    if(pos<8)return;
    assert(!heat::crc(q,8));
    ++frames;
    if(q[1]==6){
        assert(q[2]==1 && q[3]==0);
        ++writes;
        overrideF=heat::be16(q+4);
        if(fault!=Fault::LostEcho){memcpy(frame,q,8);n=8;}
        return;
    }
    assert(q[1]==4);
    if(fault==Fault::LostReadback && frames==6)return;
    if(fault==Fault::Silent || (fault==Fault::SecondMissing && !q[2] && q[3]==8))return;
    const uint16_t regs[15]={0,0,0,1299,500,1310,0,0,0,0,uint16_t(overrideF==32767?1310:overrideF)};
    const uint16_t product[]={22103,14392,12342,8257,1550,550,500,0};
    const uint16_t settings[]={overrideF,32767,0};
    frame[0]=127;frame[1]=4;frame[2]=2*q[5];n=3;
    for(unsigned i=0;i<q[5];++i){
        unsigned j=i+q[3];
        unsigned w=q[2]==0?regs[j]:q[2]==1?settings[j]:q[2]==3?product[j]:j;
        frame[n++]=w>>8;frame[n++]=w;
    }
    auto c=heat::crc(frame,n);
    frame[n++]=c;
    frame[n++]=(c>>8)^(fault==Fault::BadCrc);
}
bool pio_sm_is_rx_fifo_empty(...){return idx>=n;}
uint32_t pio_sm_get(...){return uint32_t(frame[idx++]^255)<<24;}
#include "../HeaterMonitor/Reader.h"
struct Sink {
    unsigned entries=0,fc06=0;
    void record(const heat::Diagnostics &d,uint64_t){
        assert(!d.overflow);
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
int main(){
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
    assert(reader.benchRead(r,true)&&r.tank==1299);
    Reader mixed;
    fault=Fault::SecondMissing;
    for(int i=0;i<2;i++)assert(!mixed.benchRead(r,true)&&!mixed.locked);
    fault=Fault::None;overrideF=1300;
    heat::sb::Session s;
    const char token[]="0123456789abcdef0123456789abcdef";
    s.receive(1300,token,tick,true);
    assert(mixed.setback(s,sink,r)&&!s.attempted&&!strcmp(s.result,"Already at target"));
    fault=Fault::SecondMissing;
    assert(!mixed.benchRead(r,true)&&!mixed.locked);
    frames=writes=0;fault=Fault::LostReadback;
    s.receive(1290,token,tick,true);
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
    assert(!combined.setback(s,sink,r)&&!combined.locked);
    fault=Fault::SecondMissing;
    s.receive(1280,token,tick,true);
    assert(!combined.setback(s,sink,r)&&combined.locked&&!writes);
    Reader manual;
    fault=Fault::Silent;
    for(int i=1;i<=3;i++)assert(!manual.benchRead(r,false)&&manual.locked==(i==3));
    puts("PASS shared scan lockout across polls and preflight, silent manual requests, product failure excluded");
    for(auto f:{Fault::SecondMissing,Fault::BadCrc}){
        Reader bad;
        fault=f;
        for(int i=1;i<=3;i++)assert(!bad.benchRead(r,true)&&bad.locked==(i==3));
    }
    puts("PASS PIO set/clear deadline at 5999/6000/6040 ms, FIFO wait, lost echo, silence, partial scans, CRC and recovery");
}
