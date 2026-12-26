#pragma once
#include <core_mqtt_serializer.h>
#include <string.h>

namespace wire {
inline size_t publishHeader(uint8_t *dest,size_t capacity,const char *topic,size_t length,
                            uint16_t id,bool retain){
    const size_t n=strlen(topic);
    if(!n||n>160)return 0;
    MQTTPublishInfo_t info{};
    info.qos=MQTTQoS1;
    info.retain=retain;
    info.pTopicName=topic;
    info.topicNameLength=uint16_t(n);
    info.payloadLength=length;
    size_t remaining=0,total=0,used=0;
    MQTTFixedBuffer_t buffer{dest,capacity};
    if(MQTT_GetPublishPacketSize(&info,&remaining,&total)!=MQTTSuccess)return 0;
    if(MQTT_SerializePublishHeader(&info,id,remaining,&buffer,&used)!=MQTTSuccess)return 0;
    return used;
}
}
