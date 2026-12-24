#pragma once
#include <stdint.h>
#include <string.h>
#include "Schema.h"
namespace direct {
// PubSubClient 2.8 uses a uint16_t remaining length. Stream the single larger
// retained device packet straight to its connected TCP stream between loop() calls.
// The caller must close the connection on *any* short write.
template<class Socket>
bool sendDiscovery(Socket &socket,const char *topic,const char *id,const char *session){
    size_t n=strlen(topic);
    if(n>160 || !*id || strlen(session)!=32)return false;
    uint32_t remaining=2+n+sizeof(schema)-1+ids*(strlen(id)-1)+sessions*31;
    uint8_t head[8]={0x31}; unsigned used=1;
    do{
        uint8_t octet=remaining&127;remaining>>=7;
        head[used++]=octet|(remaining?128:0);
    }while(remaining);
    head[used++]=uint8_t(n>>8);head[used++]=uint8_t(n);
    if(socket.write(head,used)!=used)return false;
    static uint8_t chunk[1152];
    size_t fill=0;
    auto push=[&](char b){
        chunk[fill++]=uint8_t(b);
        if(fill!=sizeof(chunk))return true;
        fill=0;
        return socket.write(chunk,sizeof(chunk))==sizeof(chunk);
    };
    while(*topic)if(!push(*topic++))return false;
    for(const char *p=schema;*p;p++){
        if(*p=='$'||*p=='@'){
            const char *s=*p=='$'?id:session;
            while(*s)if(!push(*s++))return false;
        }else if(!push(*p))return false;
    }
    return !fill || socket.write(chunk,fill)==fill;
}
}
