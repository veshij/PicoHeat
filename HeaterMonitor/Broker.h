#pragma once
#include <core_mqtt.h>
#include <string.h>

// Both clients run on the same thread. Coalesce each packet into one TCP
// write to avoid a separate WiFiClient timeout for every header field.
inline uint8_t mqttFrame[2432];

// Each tracked subscription requests a single QoS 0 topic.
struct MqttSubscription {
    uint16_t pending=0;
    bool granted=false;
    template<class Client> bool start(Client &client,const char *topic){
        granted=false;
        pending=client.subscribe(topic);
        return pending!=0;
    }
    const char *state()const{return pending?"pending":granted?"granted":"denied";}
    bool acknowledge(uint16_t id,bool ok){
        if(!pending || id!=pending)return false;
        pending=0;
        granted=ok;
        return true;
    }
};

// One MQTT context per TCP stream. Only the initial handshake waits for input.
template<class Tcp>
class Broker {
    MQTTContext_t ctx{};
    MQTTFixedBuffer_t fixed;
    MQTTPubAckInfo_t outgoing{},incoming{};
    MQTTStatus_t result=MQTTSuccess;
    bool handshake=false,readOnce=false,invalid=false,partial=false;
    uint32_t started=0;
    using Callback=void (*)(void*,const char*,const uint8_t*,unsigned,int);
    Callback callback=nullptr;
    void *context=nullptr;
    static Broker &owner(NetworkContext_t *net){return *reinterpret_cast<Broker*>(net);}
    static uint32_t clockMs(){return millis();}
    static int32_t send(NetworkContext_t *net,const void *data,size_t n){
        return owner(net).tcp.write(static_cast<const uint8_t*>(data),n)==n?int32_t(n):-1;
    }
    static int32_t sendVectors(NetworkContext_t *net,TransportOutVector_t *v,size_t count){
        size_t n=0;
        for(size_t i=0;i<count;++i){
            if(v[i].iov_len>sizeof(mqttFrame)-n)return -1;
            if(v[i].iov_len)memcpy(mqttFrame+n,v[i].iov_base,v[i].iov_len);
            n+=v[i].iov_len;
        }
        return send(net,mqttFrame,n);
    }
    static int32_t receive(NetworkContext_t *net,void *data,size_t n){
        auto &b=owner(net);
        // ProcessLoop makes a second read to drain oversized frames. Retire
        // that session instead of entering a blocking discard loop.
        if(!b.handshake && b.readOnce)return -1;
        b.readOnce=true;
        // Drain already buffered packets before mixing in newer TCP bytes.
        if(!n || (!b.handshake && b.ctx.index && !b.partial))return 0;
        while(b.tcp.available()<=0){
            if(!b.tcp.connected())return -1;
            if(!b.handshake)return 0;
            if(uint32_t(millis()-b.started)>=4000)return -1;
            delay(1);
        }
        return b.tcp.read(static_cast<uint8_t*>(data),n);
    }
    static void event(MQTTContext_t *ctx,MQTTPacketInfo_t *packet,MQTTDeserializedInfo_t *info){
        auto &b=owner(ctx->transportInterface.pNetworkContext);
        const auto id=info->packetIdentifier;
        if(packet->type==MQTT_PACKET_TYPE_SUBACK){
            uint8_t *codes=nullptr;
            size_t count=0;
            b.suback=id;
            b.granted=MQTT_GetSubAckStatusCodes(packet,&codes,&count)==MQTTSuccess &&
                      count==1 && codes[0]==0;
        }else if(packet->type==MQTT_PACKET_TYPE_PUBACK){
            b.puback=id;
        }else if(auto p=info->pPublishInfo){
            char topic[161];
            const size_t n=p->topicNameLength;
            if(!n || n>=sizeof(topic) || memchr(p->pTopicName,0,n) || p->qos>MQTTQoS1){
                b.invalid=true;return;
            }
            memcpy(topic,p->pTopicName,n);topic[n]=0;
            if(b.callback)b.callback(b.context,topic,static_cast<const uint8_t*>(p->pPayload),
                                     p->payloadLength,packet->type);
        }
    }
    bool ok(MQTTStatus_t status){result=status;return status==MQTTSuccess;}
public:
    template<size_t N> explicit Broker(uint8_t (&rx)[N]):fixed{rx,N}{}
    Tcp tcp;
    uint16_t puback=0,suback=0;
    bool granted=false;
    int state()const{return int(result);}
    bool connected(){return tcp.connected();}
    // Includes the unparsed tail of coalesced packets, even before NeedMoreBytes.
    bool inputPending()const{return ctx.index!=0;}
    void stop(){tcp.stop(100);}
    void disconnect(){MQTT_Disconnect(&ctx);stop();}
    template<class Address>
    bool connect(Address ip,uint16_t port,const char *name,const char *user,const char *password,
                 const char *availability=nullptr,Callback cb=nullptr,void *ownerContext=nullptr){
        stop();
        tcp.setTimeout(1800);
        if(!tcp.connect(ip,port))return ok(MQTTRecvFailed);
        callback=cb;context=ownerContext;
        partial=invalid=false;
        outgoing={};incoming={};
        TransportInterface_t io{};
        io.pNetworkContext=reinterpret_cast<NetworkContext_t*>(this);
        io.recv=receive;io.send=send;io.writev=sendVectors;
        if(!ok(MQTT_Init(&ctx,&io,clockMs,event,&fixed)) ||
           !ok(MQTT_InitStatefulQoS(&ctx,&outgoing,1,&incoming,1))){stop();return false;}
        MQTTConnectInfo_t login{};
        login.cleanSession=true;
        login.keepAliveSeconds=availability?30:90;
        login.pClientIdentifier=name;login.clientIdentifierLength=strlen(name);
        login.pUserName=user;login.userNameLength=strlen(user);
        login.pPassword=password;login.passwordLength=strlen(password);
        MQTTPublishInfo_t will{};
        if(availability){
            will.qos=MQTTQoS1;will.retain=true;
            will.pTopicName=availability;will.topicNameLength=strlen(availability);
            will.pPayload="offline";will.payloadLength=7;
        }
        bool present=false;
        handshake=true;started=millis();
        result=MQTT_Connect(&ctx,&login,availability?&will:nullptr,4000,&present);
        handshake=false;
        if(result!=MQTTSuccess || present){stop();return false;}
        return true;
    }
    uint16_t subscribe(const char *topic){
        MQTTSubscribeInfo_t sub{};
        sub.pTopicFilter=topic;sub.topicFilterLength=strlen(topic);
        const uint16_t id=MQTT_GetPacketId(&ctx);
        return ok(MQTT_Subscribe(&ctx,&sub,1,id))?id:0;
    }
    bool publish(const char *topic,const char *body,bool retain,uint16_t packet=0){
        MQTTPublishInfo_t info{};
        info.qos=packet?MQTTQoS1:MQTTQoS0;info.retain=retain;
        info.pTopicName=topic;info.topicNameLength=strlen(topic);
        info.pPayload=body;info.payloadLength=strlen(body);
        return ok(MQTT_Publish(&ctx,&info,packet));
    }
    bool loop(){
        puback=suback=0;granted=readOnce=false;
        const uint32_t now=millis();
        if(!ctx.index)started=now;
        // A queued complete packet can still be dispatched after a stall.
        // Do not accept new bytes to finish an expired fragment.
        const bool expired=now-started>=4000;
        if(expired && partial)return ok(MQTTRecvFailed);
        result=MQTT_ProcessLoop(&ctx);
        if(invalid)return ok(MQTTBadResponse);
        // Completing a previously partial packet leaves only newly read bytes.
        if(partial && result==MQTTSuccess)started=now;
        partial=result==MQTTNeedMoreBytes;
        if(expired && partial)return ok(MQTTRecvFailed);
        return partial || result==MQTTSuccess;
    }
};
