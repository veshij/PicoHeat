#pragma once
#include <stdint.h>
#include <string.h>

extern "C" uint8_t _EEPROM_start[];
namespace heat {
constexpr unsigned settingsBytes=768;
constexpr unsigned pollSlot=416;
// A failed profile commit can leave a valid new record alongside a bad byte.
// Never rewrite that sector from the old cache before a fresh boot.
inline bool profileFault=false;

// All records share a single flash sector. Verify the full XIP image, then
// roll back just the edited cache entry if the physical write failed.
template<unsigned Slot,class Store,class T>
bool saveRecord(Store &store,const T &value){
    static_assert(Slot+sizeof(T)<=settingsBytes);
    if(profileFault)return false;
    const auto *cache=store.getConstDataPtr();
    if(!cache || store.length()!=settingsBytes)return false;
    if(!memcmp(cache+Slot,&value,sizeof(T)) && !memcmp(_EEPROM_start,cache,settingsBytes))return true;
    uint8_t previous[sizeof(T)];
    memcpy(previous,cache+Slot,sizeof(T));
    // Arduino-Pico marks the image dirty here even for a same-value repair.
    auto *field=store.getDataPtr()+Slot;
    memcpy(field,&value,sizeof(T));
    if(store.commit() && !memcmp(_EEPROM_start,cache,settingsBytes))return true;
    memcpy(field,previous,sizeof(T));
    if constexpr(Slot!=pollSlot)profileFault=true;
    return false;
}
}
