#pragma once
#include "Banks.h"
#include "Setback.h"
#include "Diagnostics.h"
#include <pico/time.h>
#include <hardware/structs/io_bank0.h>
#include "pulses.pio.h"
#include <hardware/clocks.h>

// For an isolated logic-level bench adapter/emulator only. No GPIO power feed.
class Reader {
    PIO p=pio1;
    int tx=-1, rx=-1;
    unsigned failures=0;
    uint a=0,b=0;
    bool loaded=false;
    heat::Diagnostics firstFrame;
    uint64_t firstEnd=0,secondEnd=0,extraEnd=0;
    uint32_t serial=0;
    heat::Diagnostics extra;
    unsigned exception=0;
    struct Step {
        heat::Diagnostics d;
        uint64_t ended=0;
    } steps[8];
    unsigned used=0;
    bool special=false;
    uint16_t *dest=nullptr;
    unsigned writeValue=0;
    uint32_t specialCycle=0;
    bool poll(heat::Reading &r){
        heat::Scan scan;
        firstEnd=0;
        auto &d=heat::diag;
        ++d.cycle;
        if(!frame(scan,heat::Part::First))return false;
        firstEnd=time_us_64();
        firstFrame=d;
        delay(50);
        if(!frame(scan,heat::Part::Second))return false;
        if(scan.commit(r,d.cycle)){
            secondEnd=time_us_64();
            heat::banks.refreshControl(secondEnd/1000,r);
            if(heat::banks.select(millis(),r)){
                delay(50);
                bool good=frame(scan,heat::Part::First,true);
                extraEnd=time_us_64();
                heat::banks.finish(good,error,exception,d.cycle,extraEnd/1000);
                error=d.result;
            }
            return true;
        }
        d.result=error="Out of range";return false;
    }
    bool frame(heat::Scan &scan,heat::Part part,bool extended=false){
        // GP1 is dedicated to RX. Read the edge latches directly, without an
        // ISR or GPIO pulls. The two flags survive short transitions.
        const uint32_t edges=GPIO_IRQ_EDGE_RISE|GPIO_IRQ_EDGE_FALL;
        const uint32_t stall=1u<<(PIO_FDEBUG_RXSTALL_LSB+rx);
        auto &d=special?steps[used].d:(extended?extra:heat::diag);
        d.begin(gpio_get(1),pio_sm_get_rx_fifo_level(p,rx));
        pio_sm_clear_fifos(p,rx);
        p->fdebug=stall;
        gpio_acknowledge_irq(1,edges);
        uint32_t start=micros();
        d.seq=++serial;d.cycle=special?specialCycle:heat::diag.cycle;
        if(!special){
            d.function=4;
            d.base=extended?heat::banks.base():heat::base(part);
            d.bank=extended?heat::banks.bank():0;
            d.words=extended?heat::banks.words():heat::words(part);
        }
        exception=0;
        bool ok=transaction(scan,part,start,d);
        d.durationUs=micros()-start;
        d.level1=gpio_get(1);
        uint32_t raw=io_bank0_hw->intr[0]>>4;
        d.rise=(raw&GPIO_IRQ_EDGE_RISE)!=0;
        d.fall=(raw&GPIO_IRQ_EDGE_FALL)!=0;
        d.overflow=(p->fdebug&stall)!=0;
        if(d.overflow){error="FIFO overflow";ok=false;}
        d.result=error;
        return ok;
    }
    bool transaction(heat::Scan &scan,heat::Part part,uint32_t start,heat::Diagnostics &d){
        error="TX timeout";
        uint8_t q[8],reply[heat::length(heat::Part::First)];
        if(special && d.function==6)heat::sb::makeWrite(q,writeValue);
        else if(special){
            q[0]=127;q[1]=4;q[2]=d.bank;q[3]=d.base;q[4]=0;q[5]=d.words;
            uint16_t c=heat::crc(q,6);q[6]=c;q[7]=c>>8;
        }else if(d.bank)heat::banks.request(q);else heat::makeRequest(q,part);
        const unsigned wanted=d.function==6?8:5+d.words*2;
        uint32_t t=millis();
        for(uint8_t v:q){
            while(pio_sm_is_tx_fifo_full(p,tx)){
                if(millis()-t>80)return false;
                delay(1);
            }
            pio_sm_put(p,tx,(uint32_t)v<<1);
        }
        error="No reply";
        size_t n=0;
        while(millis()-t<700){
            while(!pio_sm_is_rx_fifo_empty(p,rx) && millis()-t<700){
                uint8_t b=uint8_t(~(pio_sm_get(p,rx)>>24));
                d.capture(b,micros()-start);
                if(n==0 && b!=0x7f){++d.skipped;continue;}
                if(n==wanted)continue; // Keep capturing after a rejected frame.
                error="Short reply";
                reply[n++]=b;
                if(n==5 && reply[1]==(0x80u|d.function) && !heat::crc(reply,5)){
                    exception=reply[2];error="Exception";return false;
                }
                if(n==wanted){
                    bool good;
                    if(special && d.function==6)good=!memcmp(reply,q,8);
                    else if(special && dest){
                        good=reply[1]==4&&reply[2]==d.words*2&&!heat::crc(reply,n);
                        if(good)for(unsigned i=0;i<d.words;i++)dest[i]=heat::be16(reply+3+2*i);
                    }else good=d.bank?heat::banks.accept(reply,n):scan.accept(reply,n,part);
                    error=good?"OK":"Invalid reply";
                    if(good)return true;
                }
            }
            delay(1);
        }
        return false;
    }
    friend struct heat::sb::Session;
    uint32_t now()const{return millis();}
    bool step(unsigned bank,unsigned count,uint16_t *out,heat::Scan &scan,
              heat::Part part=heat::Part::First,unsigned value=0){
        if(used>=8)return false;
        auto &s=steps[used];
        auto &d=s.d;
        d.bank=bank;d.words=count;d.base=heat::base(part);d.function=value?6:4;
        dest=out;writeValue=value;
        if(used)delay(50);
        bool good=frame(scan,part);
        s.ended=time_us_64();++used;
        return good;
    }
    bool block(unsigned id,uint16_t *out){
        const auto &region=heat::regions[id];
        heat::Scan scan;
        bool good=step(region.bank,region.count,out,scan);
        heat::banks.observed(id,good?out:nullptr,specialCycle,time_us_64()/1000);
        return good;
    }
    bool product(uint16_t *out){return block(heat::Product,out);}
    bool settings(uint16_t *out){return block(heat::Settings,out);}
    bool writeOnce(unsigned v){
        specialCycle=++heat::diag.cycle;
        heat::Scan scan;
        return step(1,1,nullptr,scan,heat::Part::First,v);
    }
    bool live(heat::Reading &r){
        heat::Scan scan;
        if(!step(0,8,nullptr,scan)||!step(0,7,nullptr,scan,heat::Part::Second)||
           !scan.commit(r,specialCycle))return false;
        lastObserved=r;
        return true;
    }
    heat::Reading lastObserved;
public:
    template<class Link> bool setback(heat::sb::Session &session,Link &link,heat::Reading &r){
        if(!session.pending)return false;
        if(!arm()){session.end("Unavailable");return false;}
        special=true;used=0;lastObserved=heat::Reading{};
        specialCycle=++heat::diag.cycle;
        delay(1000);
        session.execute(*this);
        stop();special=false;dest=nullptr;writeValue=0;
        for(unsigned i=0;i<used;i++)link.record(steps[i].d,steps[i].ended);
        if(used)heat::diag=steps[used-1].d;

        locked=false;
        bool valid=session.attempted?session.effective>=0:lastObserved.tank>=0;
        if(valid)r=lastObserved;
        return valid;
    }
    template<class Link> void record(Link &link){
        if(firstEnd)link.record(firstFrame,firstEnd);
        link.record(heat::diag,secondEnd?secondEnd:time_us_64());
        if(extraEnd)link.record(extra,extraEnd);
    }
    const char *error="Disabled";
    bool armed=false,locked=false;
    bool arm(){
        if(armed||locked)return false;
        locked=true;error="PIO error";
        if(!loaded){
            tx=pio_claim_unused_sm(p,false);rx=pio_claim_unused_sm(p,false);
            if(tx<0||rx<0||!pio_can_add_program(p,&heat_tx_program))return false;
            a=pio_add_program(p,&heat_tx_program);
            if(!pio_can_add_program(p,&heat_rx_program))return false;
            b=pio_add_program(p,&heat_rx_program);
            loaded=true;
        }
        auto oc=heat_tx_program_get_default_config(a);
        sm_config_set_clkdiv(&oc,float(clock_get_hz(clk_sys))/(2400*16));
        sm_config_set_out_pins(&oc,0,1);
        sm_config_set_set_pins(&oc,0,1);
        sm_config_set_out_shift(&oc,true,false,32);
        sm_config_set_fifo_join(&oc,PIO_FIFO_JOIN_TX);
        auto ic=heat_rx_program_get_default_config(b);
        sm_config_set_clkdiv(&ic,float(clock_get_hz(clk_sys))/(2400*64));
        sm_config_set_in_pins(&ic,1);
        sm_config_set_in_shift(&ic,true,false,32);
        sm_config_set_fifo_join(&ic,PIO_FIFO_JOIN_RX);
        pio_sm_init(p,rx,b,&ic);pio_sm_init(p,tx,a,&oc);
        pio_sm_set_consecutive_pindirs(p,rx,1,1,false);
        pio_sm_set_pins_with_mask(p,tx,1,1);
        pio_sm_set_consecutive_pindirs(p,tx,0,1,true);
        pio_gpio_init(p,1);pio_gpio_init(p,0);
        pio_sm_set_enabled(p,rx,true);pio_sm_set_enabled(p,tx,true);
        error="Waiting";armed=true;
        return true;
    }
    void stop(){
        if(armed){
            pio_sm_set_enabled(p,tx,false);pio_sm_set_enabled(p,rx,false);
            gpio_init(0);gpio_init(1);gpio_disable_pulls(0);gpio_disable_pulls(1);
            armed=false;
        }
    }
    // Only drive GPIO while performing this bounded transaction. No network
    // or USB command processing until the pins are inputs again.
    bool benchRead(heat::Reading &r,bool scheduled){
        firstEnd=secondEnd=extraEnd=0;
        if(!arm()){
            heat::diag.begin(gpio_get(1),0);
            ++heat::diag.cycle;heat::diag.function=4;heat::diag.bank=0;heat::diag.base=0;heat::diag.words=8;heat::diag.seq=++serial;
            heat::diag.result=error;
            return false;
        }
        delay(1000);
        bool good=poll(r);
        stop();
        // An empty scheduled window is expected with open pins. Keep the
        // existing lockout for bytes that fail validation or a hardware error.
        bool empty=scheduled && !heat::diag.total && !heat::diag.overflow &&
                   !strcmp(error,"No reply");
        if(good)failures=0;else if(!empty)++failures;
        locked=failures>=3;
        return good;
    }
};
