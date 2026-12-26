#include "mocks/BrokerFixture.h"
#include "../HeaterMonitor/LocalPoll.h"
static unsigned delivered=0;
static int flags=-1;
static void cb(void *context,const char *topic,const uint8_t *body,unsigned n,int header){
    assert(context==&delivered && !strcmp(topic,"demo"));
    assert((n==2&&!memcmp(body,"OK",2)) || (n==150&&body[149]=='z'));
    flags=header;
    ++delivered;
}
// A test-only pipe adapter. Python relays actual TCP traffic on loopback.
// Cap reads at three bytes to fragment the CONNACK and subsequent responses.
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif
struct Pipe:TestTcp {
    int connect(int,uint16_t){up=true;return 1;}
    int available(){return 1;}
    size_t write(const uint8_t *p,size_t n){
        fprintf(stdout,"W %zu\n",n);
        size_t sent=fwrite(p,1,n,stdout);
        fflush(stdout);
        return sent;
    }
    int read(uint8_t *p,size_t n){
        n=std::min(n,size_t(3));
        fprintf(stdout,"R %zu\n",n);fflush(stdout);
        int count=fgetc(stdin);
        if(count<=0 || size_t(count)>n)return -1;
        return fread(p,1,count,stdin)==size_t(count)?count:-1;
    }
};
static int loopback(){
#ifdef _WIN32
    _setmode(_fileno(stdout),_O_BINARY);
    _setmode(_fileno(stdin),_O_BINARY);
#endif
    uint8_t input[2432];
    Broker<Pipe> client{input};
    assert(client.connect(0,1883,"full-core","fixture","fictional","demo/avail",cb,&delivered));
    const auto id=client.subscribe("demo");
    assert(id);
    for(int i=0;i<8 && !client.suback;i++)assert(client.loop());
    assert(client.suback==id && client.granted);
    assert(client.publish("demo","OK",false));
    for(int i=0;i<16 && !delivered;i++)assert(client.loop());
    assert(delivered==1 && flags==0x30);
    assert(client.publish("demo/log","page",false,0x8001));
    for(int i=0;i<8 && !client.puback;i++)assert(client.loop());
    assert(client.puback==0x8001);
    client.disconnect();
    return 0;
}
int main(int argc,char **argv){
    if(argc==2 && !strcmp(argv[1],"--pipe"))return loopback();
    uint8_t input[2432];
    TestBroker client{input};
    auto &socket=client.tcp;
    auto startSession=[&](){
        assert(client.connect(0,1883,"local","user","pwd","demo/avail",cb,&delivered));
        assert(socket.wire[0]==0x10 && uint8_t(socket.wire[9])==0xee);
        assert(socket.wire.find("offline")!=std::string::npos);
        socket.wire.clear();
    };
    socket.limit=1;
    startSession();
    socket.limit=4096;
    MqttSubscription raw;
    assert(raw.start(client,"demo/raw") && raw.pending==1 && !strcmp(raw.state(),"pending"));
    std::string topic(130,'x');
    assert(client.subscribe(topic.c_str())==2);
    socket.feed({0x90,3,0,1});assert(client.loop()&&!client.suback);
    socket.feed({0x80,0x90,3,0,2,0});
    assert(client.loop()&&client.suback==1&&!client.granted);
    raw.acknowledge(client.suback,client.granted);
    assert(!strcmp(raw.state(),"denied"));
    assert(client.loop()&&client.suback==2&&client.granted);
    raw.acknowledge(client.suback,client.granted);
    raw.acknowledge(1,true);
    assert(!strcmp(raw.state(),"denied"));
    assert(raw.start(client,"demo/raw") && raw.pending==3);
    socket.feed({0x90,3,0,3,0});
    assert(client.loop() && client.suback==3);
    raw.acknowledge(client.suback,client.granted);
    assert(!strcmp(raw.state(),"granted"));
    puts("PASS raw subscription refusal, unrelated SUBACK, duplicate and recovery");
    puts("PASS coreMQTT CONNECT with will, SUBACK IDs, fragmented refusal, independent grant and long topic");
    heat::LocalPoll timer;timer.set(true,tick);timer.started(tick);
    auto start=tick;
    unsigned polls=0;
    for(unsigned i=0;i<=12000;i+=5){
        tick=start+i;
        if(i==0)socket.feed({0x30,8});
        if(i==3000)socket.feed({0,4});
        if(timer.due(tick)){assert(i==10000);++polls;timer.started(tick);}
        if(socket.up && !client.loop()){assert(i==4000);client.stop();}
    }
    assert(!socket.up&&!delivered&&polls==1);
    startSession();
    socket.feed({0x30,8,0,4,'d'});assert(client.loop()&&!delivered);
    tick+=3999;
    socket.feed({'e','m','o','O','K',0x30,8,0,4,'d','e','m','o','O','K'});
    assert(client.loop()&&delivered==1);
    assert(client.loop()&&delivered==2);
    socket.feed({0x30,0x9c});assert(client.loop()&&delivered==2);
    socket.feed({1,0,4,'d','e','m','o'});
    socket.bytes.insert(socket.bytes.end(),150,'z');
    assert(client.loop()&&delivered==3 && flags==0x30 && !client.puback);
    const auto writes=socket.writes;
    assert(client.publish("demo/history","{}",false,0x8001));
    assert(socket.writes==writes+1);
    socket.feed({0x40,2,0x80});assert(client.loop()&&!client.puback);
    socket.feed({1,0x31,8,0,4,'d','e','m','o','O','K'});
    assert(client.loop()&&client.puback==0x8001);
    assert(client.loop()&&delivered==4&&flags==0x31&&!client.puback);
    socket.feed({0x3a,10,0,4,'d','e','m','o',0,7,'O','K'});
    assert(client.loop()&&delivered==5&&flags==0x3a);
    assert(socket.wire.substr(socket.wire.size()-4)==std::string("\x40\x02\x00\x07",4));
    tick=0xffffff00u;socket.feed({0x30});assert(client.loop());
    tick+=4000;assert(!client.loop());
    startSession();socket.feed({0x30,0xff,0x7f});assert(!client.loop());
    puts("PASS coreMQTT fragmented stream, deadline, 10 s poll, reconnect, flags, ACK, oversize and rollover");
    startSession();
    tick+=30001;assert(client.loop() && socket.wire==std::string("\xc0\x00",2));
    socket.feed({0xd0,0});assert(client.loop());
    tick+=30001;assert(client.loop());
    tick+=5001;assert(!client.loop()&&client.state()==MQTTKeepAliveTimeout);
    startSession();socket.feed({0x30,8,0,4,'d',0,'m','o','O','K'});
    assert(!client.loop()&&delivered==5);
    startSession();socket.feed({0x40,2,0x80,1});
    assert(!client.loop() && !client.puback);
    startSession();client.disconnect();
    assert(!socket.up && socket.wire==std::string("\xe0\x00",2));
    startSession();
    socket.feed({0x90,3,0,1,0,0x90,3,0,2,0,0x30,8,0,4});
    assert(client.loop() && client.suback==1);
    tick+=3000;
    assert(client.loop() && client.suback==2);
    socket.feed({'d','e','m','o','O','K'});
    tick+=1000;
    assert(!client.loop() && delivered==5);
    puts("PASS coalesced acknowledgements do not extend a partial packet deadline");
    startSession();
    assert(client.publish("demo/log","page",false,0x8001));
    socket.feed({0x90,3,0,1,0,0x40,2,0x80,1});
    assert(client.loop() && client.suback==1 && !client.puback);
    tick+=5000;
    assert(client.loop() && client.puback==0x8001);
    assert(client.loop() && !client.puback);
    puts("PASS a complete queued PUBACK survives a five-second application stall");
    // Never spend the main packet deadline in a second CONNECT.
    socket.feed({0x90,3,0,5,0,0x30,8,0,4,'d'});
    assert(client.loop() && client.suback==5 && client.inputPending());
    assert(client.loop() && client.inputPending());
    tick+=10;
    socket.feed({'e','m','o','O','K'});
    assert(client.loop() && delivered==6 && !client.inputPending());
    puts("PASS Discovery handshake waits for coalesced tail and incomplete MQTT input");
    socket.connack={0x20};
    assert(!client.connect(0,1883,"local","user","pwd")&&!socket.up);
    puts("PASS keepalive, timeout, null topic byte, unexpected PUBACK, disconnect and partial CONNACK");
}
