#pragma once
#include <stdint.h>
#include <string.h>
#include "Monitor.h"
#include "Settings.h"
namespace heat {
// All requests share one non-reentrant reader. An on-demand scan replaces
// the next local scan and starts a new interval. Never catch up in bursts.
struct LocalPoll {
    static constexpr uint32_t interval=10000, lifetime=12500;
    uint32_t last=0;
    bool enabled=false,saved=false;
    static constexpr int slot=pollSlot;
    static constexpr uint32_t autoMark=0x1641c07e;
    void set(bool on,uint32_t now,bool startup=false){
        if(on && !enabled)last=now-interval+(startup?2500u:0u);
        enabled=on;
    }
    // The saved marker is independent of whether this boot has a usable profile.
    template<class Store> void boot(Store &store,bool configured,uint32_t now){
        uint32_t mark=0;
        store.get(slot,mark);
        saved=mark==autoMark;
        set(configured && saved,now,true);
    }
    template<class Store> bool save(Store &store,bool on){
        uint32_t mark=on?autoMark:0;
        const bool ok=saveRecord<slot>(store,mark);
        // A partial write may change the actual boot flag even on failure.
        memcpy(&mark,_EEPROM_start+slot,sizeof(mark));
        saved=mark==autoMark;
        if(!ok)store.put(slot,mark);
        return ok && saved==on;
    }
    void started(uint32_t now){last=now;}
    bool due(uint32_t now)const{return enabled && uint32_t(now-last)>=interval;}
    bool allowReconnect(uint32_t now)const{
        return !enabled || uint32_t(now-last)<interval-3200;
    }
    // A full three-frame scan can take 3.2 s. Reserve the final 6.2 s
    // of each interval for the broker handshake and normal servicing.
    bool allowHandshake(uint32_t now)const{
        return !enabled || uint32_t(now-last)<3800;
    }
    static bool current(const Stats &st,uint32_t now){
        return st.valid && fresh(now,st.last);
    }
    static bool fresh(uint32_t now,uint32_t sampled){
        return uint32_t(now-sampled)<=lifetime;
    }
};
}
