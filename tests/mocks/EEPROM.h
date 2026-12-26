#pragma once
#include <stdint.h>
#include <string.h>

// Separate cache and durable bytes, like the Arduino-Pico EEPROM driver.
extern "C" { inline uint8_t _EEPROM_start[768]={}; }
struct Memory {
    void begin(unsigned){reboot();}
    uint8_t ram[768]={};
    unsigned writes=0;
    bool ok=true,skip=false,damage=false,dirty=false;
    void reboot(){memcpy(ram,_EEPROM_start,sizeof(ram));dirty=false;}
    uint8_t *getDataPtr(){dirty=true;return ram;}
    unsigned length(){return sizeof(ram);}
    const uint8_t *getConstDataPtr(){return ram;}
    template<class T>void get(int slot,T &v){memcpy(&v,ram+slot,sizeof(v));}
    template<class T>void put(int slot,const T &v){
        if(memcmp(ram+slot,&v,sizeof(v)))memcpy(getDataPtr()+slot,&v,sizeof(v));
    }
    bool commit(){
        if(!dirty)return true;
        dirty=false;
        ++writes;
        if(ok&&!skip)memcpy(_EEPROM_start,ram,sizeof(ram));
        if(damage)_EEPROM_start[767]^=1;
        return ok;
    }
};
inline Memory EEPROM;
