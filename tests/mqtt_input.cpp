// Exercise the installed PubSubClient with an in-memory TCP adapter.
#include <cstdio>
#include <cassert>
#include <cstring>
#include <vector>
#include <string>
#include "PubSubClient.h"
#include "../HeaterMonitor/MqttInput.h"
#include "../HeaterMonitor/LocalPoll.h"

static uint32_t tick=100;
extern "C" uint32_t millis(){return tick;}
struct Mock: Client {
    bool up=false;
    std::vector<uint8_t> bytes;
    size_t pos=0;
    void feed(std::initializer_list<uint8_t> v){bytes.insert(bytes.end(),v);}
    int connect(IPAddress,uint16_t) override {
        bytes.clear();pos=0;up=true;
        feed({0x20,2,0,0});return 1;
    }
    int connect(const char*,uint16_t) override {return connect(IPAddress(),0);}
    size_t write(uint8_t) override {return 1;}
    size_t write(const uint8_t*,size_t n) override {return n;}
    int available() override {return int(bytes.size()-pos);}
    int read() override {return pos<bytes.size()?bytes[pos++]:-1;}
    int read(uint8_t *out,size_t n) override {
        assert(pos+n<=bytes.size());
        memcpy(out,bytes.data()+pos,n);pos+=n;return int(n);
    }
    int peek() override {return -1;}
    void flush() override {}
    void stop() override {up=false;}
    uint8_t connected() override {return up;}
    operator bool() override {return up;}
};
static unsigned delivered=0;
static void cb(char*topic,uint8_t*body,unsigned n){
    assert(!strcmp(topic,"demo"));
    assert((n==2&&!memcmp(body,"OK",2)) || (n==150&&body[149]=='z'));
    ++delivered;
}
int main(){
    MqttInput<Mock,2432> socket;
    PubSubClient client(IPAddress(127,0,0,1),1883,cb,socket);
    client.setKeepAlive(30);client.setSocketTimeout(4);client.setBufferSize(2432);
    assert(client.connect("local"));
    CommandSubscription set,clear;
    assert(socket.subscribeCommand(client,"demo/set",set) && set.pending==2);
    std::string topic(130,'x');
    assert(socket.subscribeCommand(client,topic.c_str(),clear) && clear.pending==3);
    auto pump=[&](){
        socket.beginDispatch();
        assert(client.loop());
        set.acknowledge(socket.suback,socket.granted);
        clear.acknowledge(socket.suback,socket.granted);
    };
    socket.feed({0x90,3,0,2});pump();
    assert(!set.granted && set.pending==2);
    socket.feed({0x80,0x90,3,0,3,0});pump();
    assert(!set.pending && !set.granted && !clear.granted);
    pump();assert(!set.granted && clear.granted && !clear.pending);
    puts("PASS PubSubClient SUBACK IDs, fragmented refusal, independent grant and long topic");
    heat::LocalPoll timer;timer.set(true,tick);timer.started(tick);
    auto start=tick;
    unsigned polls=0;
    for(unsigned i=0;i<=12000;i+=5){
        tick=start+i;
        if(i==0)socket.feed({0x30,8});
        if(i==3000)socket.feed({0,4});
        if(timer.due(tick)){assert(i==10000);++polls;timer.started(tick);}
        if(socket.up){
            assert(client.loop());
            if(socket.inputFailed()){assert(i==4000);socket.stop();}
        }
    }
    assert(!socket.up&&!delivered&&polls==1);
    socket.newStream();assert(client.connect("local"));
    socket.feed({0x30,8,0,4,'d'});assert(client.loop()&&!delivered);
    tick+=3999;
    socket.feed({'e','m','o','O','K',0x30,8,0,4,'d','e','m','o','O','K'});
    assert(client.loop()&&delivered==1);
    assert(client.loop()&&delivered==2);
    socket.feed({0x30,0x9c});assert(client.loop()&&delivered==2);
    socket.feed({1,0,4,'d','e','m','o'});
    socket.bytes.insert(socket.bytes.end(),150,'z');
    assert(client.loop()&&delivered==3);
    assert(socket.header==0x30 && !socket.puback);
    socket.beginDispatch();
    socket.feed({0x40,2,0x80});assert(client.loop());
    assert(socket.header==-1 && socket.puback==0);
    socket.feed({1,0x30,8,0,4,'d','e','m','o','O','K'});
    assert(client.loop()&&socket.header==0x40&&socket.puback==0x8001);
    socket.beginDispatch();
    assert(client.loop()&&delivered==4&&socket.header==0x30&&!socket.puback);
    socket.beginDispatch();assert(client.loop()&&socket.header==-1&&!socket.puback);
    tick=0xffffff00u;socket.feed({0x30});assert(!socket.available());
    tick+=4000;assert(!socket.available()&&socket.inputFailed());
    socket.newStream();socket.feed({0x30,0xff,0x7f});assert(!socket.available()&&socket.inputFailed());
    puts("PASS PubSubClient fragmented stream, packet deadline, poll at 10 s, reconnect, multiple packets and rollover");
}
