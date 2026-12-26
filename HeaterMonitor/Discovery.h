#pragma once
#include "Monitor.h"
#include <stdlib.h>
namespace heat {
// R7 bit order. Device Discovery metadata is generated in Schema.h.
constexpr const char *faultKeys[]={
    "flag_turning_off",
    "flag_cutoff",
    "flag_dial_or_memory",
    "flag_drive_discharge",
    "flag_drive_voltage",
    "flag_reserved_5",
    "flag_leak",
    "flag_voltage_level",
    "flag_manifold",
    "flag_dial_driver",
    "flag_info_block",
    "flag_ntc",
    "flag_electronics",
    "flag_door_sensor",
    "flag_reserved_14",
    "flag_thermopile_low",
};
static_assert(sizeof(faultKeys)/sizeof(faultKeys[0])==16);
inline const char *mode(uint16_t x){
    return x==0?"OFF":x==1?"PILOT":x>=100 && x<=2000?"SET":"UNKNOWN";
}
inline const char *sensor(uint16_t x){
    return x==4025?"NO_SAMPLE":x<201||x>4024?"INVALID":"VALID";
}
struct JsonState{
    char *dst;
    size_t cap,used=0;
    bool ok=true;
    void put(const char *key,const char *literal){
        if(!ok)return;
        int n=snprintf(dst+used,cap-used,"%c\"%s\":%s",used?',':'{',key,literal);
        if(n<=0||size_t(n)>=cap-used){ok=false;return;}
        used+=size_t(n);
    }
    void text(const char *key,const char *s){
        char b[32];snprintf(b,sizeof(b),"\"%s\"",s);put(key,b);
    }
    void flag(const char *key,bool v){text(key,v?"ON":"OFF");}
    void number(const char *key,unsigned long v){
        char b[20];snprintf(b,sizeof(b),"%lu",v);put(key,b);
    }
    void tenth(const char *key,int x){
        char b[20];snprintf(b,sizeof(b),"%s%d.%d",x<0?"-":"",abs(x)/10,abs(x)%10);put(key,b);
    }
    void setpoint(const char *key,const char *type,uint16_t x){
        text(type,mode(x));
        if(x>=100 && x<=2000)tenth(key,x);else put(key,"null");
    }
    void ntc(const char *key,const char *type,uint16_t x){
        text(type,sensor(x));
        if(x<201||x>4024)put(key,"null");
        else number(key,(unsigned long)(x*2100.0/(4095.01-x)+0.5));
    }
    int close(){
        if(!ok||used+2>cap)return 0;
        dst[used++]='}';dst[used]=0;return int(used);
    }
};
inline int payload(char *dst,size_t n,const Stats &st,const Reading &r){
    if(!st.valid)return 0;
    JsonState j{dst,n};
    const auto &w=r.regs;
    j.number("cycle",r.cycle);
    j.flag("heating",r.heat);j.number("starts",st.starts);
    j.number("seconds",(unsigned long)(st.runtime/1000));
    j.tenth("tank",r.tank);j.number("faults",w[7]);
    for(unsigned i=0;i<15;++i){
        char k[6];snprintf(k,sizeof(k),"r%u",i);j.number(k,w[i]);
    }
    j.ntc("ntc_right_ohm","ntc_right_status",w[0]);
    j.ntc("ntc_left_ohm","ntc_left_status",w[1]);
    j.tenth("ntc",int16_t(w[2]));j.tenth("mcu",int16_t(w[4]));
    j.setpoint("dial","dial_mode",w[5]);
    j.setpoint("target","target_mode",w[10]);
    j.tenth("hysteresis",w[11]);
    j.setpoint("previous_target","previous_mode",w[12]);
    j.tenth("previous_hysteresis",w[13]);
    j.flag("manifold_drive",(w[6]&0x3f00)!=0);
    j.number("heat_bits",w[6]&63);j.number("drive_bits",(w[6]>>8)&63);
    j.number("status_other",w[6]&0xc0c0);
    for(unsigned i=0;i<16;++i)j.flag(faultKeys[i],(w[7]&(1u<<i))!=0);
    return j.close();
}
}
