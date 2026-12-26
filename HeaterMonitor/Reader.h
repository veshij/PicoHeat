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
    uint32_t serial=0;
    unsigned exception=0;
    struct Step {
        heat::Diagnostics d;
        uint64_t ended=0;
    } steps[8];
    unsigned used=0;
    heat::Scan scan;
    heat::Reading lastObserved;

    bool poll(heat::Reading &r,bool scheduled){
        ++heat::diag.cycle;
        const bool ok=live(r,scheduled);
        heat::diag=steps[used-1].d;
        if(!ok)return false;
        heat::banks.refreshControl(steps[used-1].ended/1000,r);
        if(heat::banks.select(millis(),r)){
            const bool good=step(heat::banks.bank(),heat::banks.base(),heat::banks.words());
            heat::banks.finish(good,error,exception,r.cycle,steps[used-1].ended/1000);
            error=heat::diag.result; // the base reading is still valid
        }
        return true;
    }

    // One transaction log for base reads, optional snapshots and Setback checks.
    bool step(unsigned bank,unsigned offset,unsigned count,uint16_t *out=nullptr,heat::sb::Session *write=nullptr){
        if(used>=8 || !count || count>8)return false;
        if(used)delay(50);
        Step &s=steps[used];
        auto &d=s.d;
        d.bank=bank; d.base=offset; d.words=count; d.function=write?6:4;
        // GP1 is dedicated to RX. Read the edge latches directly, without an
        // ISR or GPIO pulls. The two flags survive short transitions.
        const uint32_t edges=GPIO_IRQ_EDGE_RISE|GPIO_IRQ_EDGE_FALL;
        const uint32_t stall=1u<<(PIO_FDEBUG_RXSTALL_LSB+rx);
        d.begin(gpio_get(1),pio_sm_get_rx_fifo_level(p,rx));
        pio_sm_clear_fifos(p,rx);
        p->fdebug=stall;
        gpio_acknowledge_irq(1,edges);
        uint32_t start=micros();
        exception=0;
        bool ok=transaction(d,start,out,write);
        // The Setback status carries pre-send errors. Only log FC06 after TX starts.
        if(write && !write->attempted)return false;
        ++used;
        d.seq=++serial;
        if(write)++heat::diag.cycle;
        d.cycle=heat::diag.cycle;
        d.durationUs=micros()-start;
        d.level1=gpio_get(1);
        uint32_t raw=io_bank0_hw->intr[0]>>4;
        d.rise=(raw&GPIO_IRQ_EDGE_RISE)!=0;
        d.fall=(raw&GPIO_IRQ_EDGE_FALL)!=0;
        d.overflow=(p->fdebug&stall)!=0;
        if(d.overflow){error="FIFO overflow";ok=false;}
        d.result=error;
        s.ended=time_us_64();
        return ok;
    }
    bool transaction(heat::Diagnostics &d,uint32_t start,uint16_t *out,heat::sb::Session *write){
        error="TX timeout";
        uint8_t q[8],reply[heat::length(heat::Part::First)];
        if(write)heat::sb::makeWrite(q,write->requested);
        else heat::makeRead(q,d.bank,d.base,d.words);
        const unsigned wanted=d.function==6?8:5+d.words*2;
        uint32_t t=millis();
        for(unsigned i=0;i<sizeof(q);++i){
            while(pio_sm_is_tx_fifo_full(p,tx)){
                if(millis()-t>80)return false;
                delay(1);
            }
            if(i==0 && write && !write->beginWrite(millis())){
                error="Expired";
                return false;
            }
            pio_sm_put(p,tx,uint32_t(q[i])<<1);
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
                    if(write)good=!memcmp(reply,q,8);
                    else if(!d.bank)good=scan.accept(reply,n,d.base?heat::Part::Second:heat::Part::First);
                    else if(out)good=heat::decodeRead(reply,n,d.words,out);
                    else good=heat::banks.accept(reply,n);
                    error=good?"OK":"Invalid reply";
                    if(good)return true;
                }
            }
            delay(1);
        }
        return false;
    }
    friend struct heat::sb::Session;
    bool block(unsigned id,uint16_t *out){
        const auto &region=heat::regions[id];
        bool good=step(region.bank,region.start,region.count,out);
        heat::banks.observed(id,good?out:nullptr,heat::diag.cycle,time_us_64()/1000);
        return good;
    }
    bool product(uint16_t *out){return block(heat::Product,out);}
    bool settings(uint16_t *out){return block(heat::Settings,out);}
    bool writeOnce(heat::sb::Session &request){
        error="TX unavailable";
        return step(1,0,1,nullptr,&request);
    }
    bool basePart(heat::Part part){
        return step(0,heat::base(part),heat::words(part));
    }
    // Scheduled, manual, preflight and readback scans share one failure streak.
    bool live(heat::Reading &r,bool scheduled=false){
        scan={};
        const bool first=basePart(heat::Part::First);
        if(first && basePart(heat::Part::Second)){
            if(scan.commit(r,heat::diag.cycle)){
                failures=0;
                lastObserved=r;
                return true;
            }
            steps[used-1].d.result=error="Out of range";
        }
        const auto &d=steps[used-1].d;
        const bool silent=scheduled && !first && !d.total && !d.overflow && !strcmp(error,"No reply");
        if(!silent)++failures;
        return false;
    }
public:
    template<class Link> bool setback(heat::sb::Session &session,Link &link,heat::Reading &r){
        if(!session.pending)return false;
        if(!arm()){session.end("Unavailable");return false;}
        used=0;lastObserved=heat::Reading{};
        ++heat::diag.cycle;
        delay(1000);
        session.execute(*this);
        stop();
        record(link);
        if(used)heat::diag=steps[used-1].d;

        bool valid=session.attempted?session.effective>=0:lastObserved.tank>=0;
        if(valid)r=lastObserved;
        return valid;
    }
    template<class Link> void record(Link &link){
        if(!used)link.record(heat::diag,time_us_64());
        for(unsigned i=0;i<used;i++)link.record(steps[i].d,steps[i].ended);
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
            locked=failures>=3;
        }
    }
    // Only drive GPIO while performing this bounded transaction. No network
    // or USB command processing until the pins are inputs again.
    bool benchRead(heat::Reading &r,bool scheduled){
        used=0;
        if(!arm()){
            heat::diag.begin(gpio_get(1),0);
            ++heat::diag.cycle;heat::diag.function=4;heat::diag.bank=0;heat::diag.base=0;heat::diag.words=8;heat::diag.seq=++serial;
            heat::diag.result=error;
            return false;
        }
        delay(1000);
        bool good=poll(r,scheduled);
        stop();
        return good;
    }
};
