#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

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
    char hex[capacity*2+1]={};
    const char *result="Not tested";
    void begin(unsigned level,unsigned pre){
        ++seq; total=skipped=0; queued=pre; level0=level;level1=level;
        rise=fall=overflow=false; firstUs=-1;durationUs=0;
        hex[0]=0;result="Polling";
    }
    void capture(uint8_t byte,unsigned elapsedUs){
        static const char digits[]="0123456789ABCDEF";
        if(!total)firstUs=int(elapsedUs);
        if(total<capacity){
            hex[2*total]=digits[byte>>4];
            hex[2*total+1]=digits[byte&15];
            hex[2*total+2]=0;
        }
        ++total;
    }
    void format(char *dst,size_t n)const{
        snprintf(dst,n,
          "{\"seq\":%lu,\"cycle\":%lu,\"base\":%u,\"bank\":%u,\"function\":%u,\"words\":%u,\"bytes\":%u,\"skipped\":%u,\"pre\":%u,\"start\":%u,\"end\":%u,"
          "\"rise\":%u,\"fall\":%u,\"overflow\":%u,\"first_us\":%d,\"window_us\":%u,"
          "\"truncated\":%u,\"result\":\"%s\",\"hex\":\"%s\"}",
          (unsigned long)seq,(unsigned long)cycle,base,bank,function,words?words:(base?7u:8u),total,skipped,queued,level0,level1,unsigned(rise),unsigned(fall),
          unsigned(overflow),firstUs,durationUs,unsigned(total>capacity),result,hex);
    }
};
inline Diagnostics diag;
}
