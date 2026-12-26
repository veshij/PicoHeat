#pragma once
#include <stdint.h>
#include <stddef.h>

inline unsigned mqttPuback(const uint8_t *packet,size_t n){
    if(n!=4 || packet[0]!=0x40 || packet[1]!=2)return 0;
    return (unsigned(packet[2])<<8)|packet[3];
}

// Each HA command has one QoS 0 topic and a distinct packet ID.
struct CommandSubscription {
    uint16_t pending=0;
    bool granted=false;
    void acknowledge(uint16_t id,bool ok){
        if(!pending || id!=pending)return;
        pending=0;
        granted=ok;
    }
};

// PubSubClient 2.8 expects one complete packet and waits per byte. Assemble
// it from already available TCP bytes before letting the library read it.
// Base::read(buffer, count) must be a nonblocking read of buffered bytes.
template<class Base, size_t Capacity>
class MqttInput : public Base {
    uint8_t packet[Capacity];
    size_t used=0, total=0, cursor=0;
    uint32_t started=0, remaining=0;
    bool failed=false;
    uint16_t subscribeId=0;
    void clearPacket(){used=total=cursor=remaining=0;}
    int reject(){failed=true;return 0;}
    bool valid()const{
        // Check the variable header before handing a PUBLISH to the library.
        if((packet[0]&0xf0)!=0x30)return true;
        if(remaining<2)return false;
        const size_t body=total-remaining;
        const unsigned topic=(unsigned(packet[body])<<8)|packet[body+1];
        const unsigned qos=(packet[0]>>1)&3;
        return topic && qos<=1 && 2+topic+(qos?2:0)<=remaining;
    }
public:
    using Base::read;
    using Base::write;
    // PubSubClient 2.8 sends each SUBSCRIBE in one write. Capture its actual ID
    // instead of assuming the library's initial sequence or subscription order.
    size_t write(const uint8_t *data,size_t n) override {
        const size_t sent=Base::write(data,n);
        if(sent==n && n>=5 && data[0]==0x82){
            size_t i=1;
            while(i<n && (data[i]&128))++i;
            if(i+2<n)subscribeId=(uint16_t(data[i+1])<<8)|data[i+2];
        }
        return sent;
    }
    template<class Client> bool subscribeCommand(Client &client,const char *topic,CommandSubscription &sub){
        sub={};
        subscribeId=0;
        if(!client.subscribe(topic,0) || !subscribeId)return false;
        sub.pending=subscribeId;
        return true;
    }
    static constexpr uint32_t timeoutMs=4000;
    // PubSubClient consumes at most one packet per loop iteration.
    int header=-1;
    unsigned puback=0;
    uint16_t suback=0;
    bool granted=false;
    void beginDispatch(){header=-1;puback=suback=0;granted=false;}
    void newStream(){clearPacket();beginDispatch();failed=false;}
    bool inputFailed()const{return failed;}
    int available() override {
        if(failed)return 0;
        if(total && used==total)return int(total-cursor);
        const uint32_t now=millis();
        if(used && uint32_t(now-started)>=timeoutMs)return reject();
        int ready=Base::available();
        if(ready<=0)return 0;
        if(!used)started=now;
        // Fixed header and up to four MQTT Remaining Length octets.
        while(!total && ready>0){
            if(used>=5 || Base::read(packet+used,1)!=1)return reject();
            const uint8_t v=packet[used++];
            --ready;
            if(used==1)continue;
            remaining|=uint32_t(v&127)<<(7*(used-2));
            if(remaining>Capacity-used)return reject();
            if(!(v&128))total=used+remaining;
            else if(used==5)return reject();
        }
        if(!total)return 0;
        if(used<total && ready>0){
            const size_t n=size_t(ready)<total-used?size_t(ready):total-used;
            const int got=Base::read(packet+used,n);
            if(got<0 || size_t(got)>n)return reject();
            used+=size_t(got);
        }
        if(used!=total)return 0;
        return valid()?int(total):reject();
    }
    int read() override {
        if(failed||!total||used!=total)return -1;
        const int v=packet[cursor++];
        if(cursor==total){
            header=packet[0];
            puback=mqttPuback(packet,total);
            if(header==0x90 && total==5 && packet[1]==3){
                suback=(uint16_t(packet[2])<<8)|packet[3];
                granted=packet[4]==0;
            }
            clearPacket();
        }
        return v;
    }
};
