#pragma once
#include <stdint.h>
namespace heat {
// All requests share one non-reentrant reader. An on-demand scan replaces
// the next local scan and starts a new interval. Never catch up in bursts.
struct LocalPoll {
    static constexpr uint32_t interval=10000, lifetime=12500;
    uint32_t last=0;
    bool enabled=false;
    void set(bool on,uint32_t now,bool startup=false){
        if(on && !enabled)last=now-interval+(startup?2500u:0u);
        enabled=on;
    }
    void started(uint32_t now){last=now;}
    bool due(uint32_t now)const{return enabled && uint32_t(now-last)>=interval;}
    bool allowReconnect(uint32_t now)const{
        return !enabled || uint32_t(now-last)<interval-3200;
    }
    static bool fresh(uint32_t now,uint32_t sampled){
        return uint32_t(now-sampled)<=lifetime;
    }
};
}
