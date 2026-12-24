#pragma once
#include "Monitor.h"

namespace heat {
// The first line keeps both temperatures visible, including tenths.
// The controller's heating bit is an indication, not flame confirmation.
inline void lcdReading(const Reading &r,bool fresh,const char *network,char (&a)[17],char (&b)[17]){
    if(r.tank<0){
        snprintf(a,17,"T: --.- S: --.-F");
        snprintf(b,17,"Burner -- %6.6s",network);
        return;
    }
    char set[12]=" --.-";
    if(r.target>=0)snprintf(set,sizeof(set),"%3d.%d",r.target/10,r.target%10);
    snprintf(a,17,"T:%3d.%d S:%5.5sF",r.tank/10,r.tank%10,set);
    const char *flag=r.heat?"ON":"OFF";
    if(!fresh)snprintf(b,17,"Last burner %-3s%s",flag,r.problems>0?"!":" ");
    else if(r.problems>0)snprintf(b,17,"Burner %-3s !%04X",flag,unsigned(r.problems)&0xffff);
    else snprintf(b,17,"Burner %-3s %5.5s",flag,network);
}
}
