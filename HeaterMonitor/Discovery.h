#pragma once
#include "Monitor.h"
#include <stdlib.h>
namespace heat {
struct Field { const char *key,*name,*extra; bool binary; };
const Field fields[]={
    {"heating","Heating","\"device_class\":\"heat\",",true},
    {"starts","Starts since boot","\"state_class\":\"total_increasing\",",false},
    {"seconds","Runtime since boot","\"state_class\":\"total_increasing\",\"device_class\":\"duration\",\"unit_of_measurement\":\"s\",",false},
    {"tank","Estimated tank temperature","\"state_class\":\"measurement\",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°F\",",false},
    {"target","Effective setpoint","\"state_class\":\"measurement\",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°F\",",false},
    {"faults","Problem flags","\"entity_category\":\"diagnostic\",",false},
    {"r0","R0 Right NTC ADC (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r1","R1 Left NTC ADC (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r2","R2 NTC temperature (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r3","R3 Tank estimate (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r4","R4 MCU temperature (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r5","R5 Dial (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r6","R6 Status word (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r7","R7 Problem mask (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r8","R8 Reserved (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r9","R9 Solenoid drive (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r10","R10 Effective setpoint (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r11","R11 Hysteresis (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r12","R12 Previous setpoint (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r13","R13 Previous hysteresis (raw)","\"entity_category\":\"diagnostic\",",false},
    {"r14","R14 Reserved (raw)","\"entity_category\":\"diagnostic\",",false},
    {"ntc_right_ohm","Right NTC resistance","\"device_class\":\"resistance\",\"unit_of_measurement\":\"Ω\",",false},
    {"ntc_left_ohm","Left NTC resistance","\"device_class\":\"resistance\",\"unit_of_measurement\":\"Ω\",",false},
    {"ntc_right_status","Right NTC sample","\"entity_category\":\"diagnostic\",",false},
    {"ntc_left_status","Left NTC sample","\"entity_category\":\"diagnostic\",",false},
    {"ntc","NTC temperature","\"state_class\":\"measurement\",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°F\",",false},
    {"mcu","Controller temperature","\"state_class\":\"measurement\",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°F\",",false},
    {"dial","Dial setting","\"state_class\":\"measurement\",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°F\",",false},
    {"dial_mode","Dial mode","\"entity_category\":\"diagnostic\",",false},
    {"target_mode","Setpoint mode","\"entity_category\":\"diagnostic\",",false},
    {"hysteresis","Hysteresis","\"unit_of_measurement\":\"°F\",",false},
    {"previous_target","Previous setpoint","\"state_class\":\"measurement\",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°F\",",false},
    {"previous_mode","Previous setpoint mode","\"entity_category\":\"diagnostic\",",false},
    {"previous_hysteresis","Previous hysteresis","\"unit_of_measurement\":\"°F\",",false},
    {"manifold_drive","Manifold drive sample (inferred)","\"entity_category\":\"diagnostic\",",true},
    {"heat_bits","Heat request bits","\"entity_category\":\"diagnostic\",",false},
    {"drive_bits","Drive sample bits","\"entity_category\":\"diagnostic\",",false},
    {"status_other","Unassigned status bits","\"entity_category\":\"diagnostic\",",false},
    {"flag_turning_off","R7 bit 0 - turning off (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_cutoff","R7 bit 1 - cutoff (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_dial_or_memory","R7 bit 2 - dial or memory (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_drive_discharge","R7 bit 3 - drive discharge (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_drive_voltage","R7 bit 4 - drive voltage (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_reserved_5","R7 bit 5 - reserved 5 (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_leak","R7 bit 6 - leak (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_voltage_level","R7 bit 7 - voltage level (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_manifold","R7 bit 8 - manifold (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_dial_driver","R7 bit 9 - dial driver (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_info_block","R7 bit 10 - info block (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_ntc","R7 bit 11 - ntc (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_electronics","R7 bit 12 - electronics (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_door_sensor","R7 bit 13 - door sensor (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_reserved_14","R7 bit 14 - reserved 14 (tentative)","\"entity_category\":\"diagnostic\",",true},
    {"flag_thermopile_low","R7 bit 15 - thermopile low (tentative)","\"entity_category\":\"diagnostic\",",true},
};
inline bool discovery(const char *id,size_t index,char *topic,size_t nt,char *body,size_t nb){
    if(index>=sizeof(fields)/sizeof(fields[0]))return false;
    const Field &f=fields[index];
    int t=snprintf(topic,nt,"homeassistant/%s/%s/%s/config",f.binary?"binary_sensor":"sensor",id,f.key);
    int b=snprintf(body,nb,
        "{\"name\":\"%s\",\"unique_id\":\"%s_%s\","
        "\"state_topic\":\"picoheat/%s/state\",\"value_template\":\"{{ value_json.%s }}\","
        "\"availability_topic\":\"picoheat/%s/availability\",\"expire_after\":30,%s"
        "\"device\":{\"identifiers\":[\"%s\"],\"name\":\"Water heater COM\","
        "\"model\":\"Pico 2 W\",\"sw_version\":\"1.13\"}}",
        f.name,id,f.key,id,f.key,id,f.extra,id);
    return t>0&&size_t(t)<nt&&b>0&&size_t(b)<nb;
}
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
    constexpr size_t count=sizeof(fields)/sizeof(fields[0]);
    static_assert(count==54,"Maintain the final 16 entries in R7 bit order");
    for(unsigned i=0;i<16;++i)j.flag(fields[count-16+i].key,(w[7]&(1u<<i))!=0);
    return j.close();
}
}
