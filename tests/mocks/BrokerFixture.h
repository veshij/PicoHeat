#pragma once
#include <cassert>
#include <cstring>
#include <cstdint>
#include <string>
#include <vector>
static uint32_t tick=100;
static uint32_t millis(){return tick;}
static void delay(unsigned n){tick+=n;}
#include "../../HeaterMonitor/Broker.h"

struct TestTcp {
    bool up=false,partial=false;
    std::vector<uint8_t> bytes;
    std::string wire;
    size_t pos=0,limit=4096,writes=0;
    std::vector<uint8_t> connack{0x20,2,0,0};
    void feed(std::initializer_list<uint8_t> v){bytes.insert(bytes.end(),v);}
    void setTimeout(unsigned){}
    int connect(int,uint16_t){
        up=true;bytes=connack;pos=0;wire.clear();
        return 1;
    }
    size_t write(const uint8_t *p,size_t n){
        ++writes;
        wire.append((const char*)p,n);
        return partial?n-1:n;
    }
    int available(){return int(bytes.size()-pos);}
    int read(uint8_t *out,size_t n){
        n=std::min(std::min(n,bytes.size()-pos),limit);
        memcpy(out,bytes.data()+pos,n);pos+=n;return int(n);
    }
    void stop(unsigned){up=false;}
    bool connected(){return up;}
};
struct TestBroker:Broker<TestTcp>{
    using Broker<TestTcp>::Broker;
    void reopen(){
        assert(connect(0,1883,"local","test","pass"));
        tcp.wire.clear();
    }
    unsigned ack(const uint8_t *p,size_t n){
        tcp.bytes.insert(tcp.bytes.end(),p,p+n);
        return loop()?puback:0;
    }
};
