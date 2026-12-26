#pragma once
#include <stdio.h>
#include <stdarg.h>

// Append to caller-owned storage. Zero space marks a failed serialization.
namespace heat {
// Scratch space for one synchronous MQTT publication. Callers retain
// separate storage for messages that must survive the current call.
using Payload = char[2048];
struct JsonBuffer {
    char *p;size_t left;
    void add(const char *fmt,...){
        if(!left)return;
        va_list args;va_start(args,fmt);
        int n=vsnprintf(p,left,fmt,args);va_end(args);
        if(n<0 || size_t(n)>=left){left=0;return;}
        p+=n;left-=n;
    }
};
}
