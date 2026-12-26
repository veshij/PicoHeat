#pragma once
#include <stdint.h>
#include <stddef.h>
#include "JsonBuffer.h"

namespace heat {
// Capture the byte stream produced by the PIO, before checking address or CRC.
// An RX edge is an indication of activity only. There is no voltage measurement.
struct Diagnostics {
    static constexpr unsigned capacity=256;
    uint32_t seq=0,cycle=0;
    unsigned function=4,base=0,bank=0,words=0;
    unsigned total=0,skipped=0,queued=0,level0=0,level1=0;
    bool rise=false,fall=false,overflow=false;
    int firstUs=-1;
    unsigned durationUs=0;
    uint8_t bytes[capacity]={};
    const char *result="Not tested";
    void begin(unsigned level,unsigned pre){
        ++seq; total=skipped=0; queued=pre; level0=level;level1=level;
        rise=fall=overflow=false; firstUs=-1;durationUs=0;
        result="Polling";
    }
    void capture(uint8_t byte,unsigned elapsedUs){
        if(!total)firstUs=int(elapsedUs);
        if(total<capacity)bytes[total]=byte;
        ++total;
    }
    void append(JsonBuffer &j)const{
        // Only expand the captured bytes when serializing a frame.
        static constexpr char digits[]="0123456789ABCDEF";
        char hex[2*capacity+1];
        const unsigned count=total<capacity?total:capacity;
        for(unsigned i=0;i<count;i++){
            hex[2*i]=digits[bytes[i]>>4];
            hex[2*i+1]=digits[bytes[i]&15];
        }
        hex[2*count]=0;
        j.add(
          "{\"seq\":%lu,\"cycle\":%lu,\"base\":%u,\"bank\":%u,\"function\":%u,\"words\":%u,\"bytes\":%u,\"skipped\":%u,\"pre\":%u,\"start\":%u,\"end\":%u,"
          "\"rise\":%u,\"fall\":%u,\"overflow\":%u,\"first_us\":%d,\"window_us\":%u,"
          "\"truncated\":%u,\"result\":\"%s\",\"hex\":\"%s\"}",
          (unsigned long)seq,(unsigned long)cycle,base,bank,function,words?words:(base?7u:8u),total,skipped,queued,level0,level1,unsigned(rise),unsigned(fall),
          unsigned(overflow),firstUs,durationUs,unsigned(total>capacity),result,hex);
    }
    void format(char *dst,size_t n)const{
        JsonBuffer j{dst,n};
        append(j);
        if(!j.left && n)dst[0]=0;
    }
};
inline Diagnostics diag;
}
