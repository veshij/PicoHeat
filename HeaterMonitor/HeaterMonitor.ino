// PicoHeat COM 1.13 | Bench only. Direct Home Assistant MQTT.
#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <LiquidCrystal.h>
#include <EEPROM.h>
#include "Display.h"
#include "Network.h"
#include "Reader.h"

LiquidCrystal lcd(10,11,12,13,14,15);
heat::Config cfg{};
heat::Stats stats;
heat::Reading current;
Network net;
Reader reader;
heat::LocalPoll timer10;
uint32_t displayTick=0;
bool savedAuto=false;
bool stateChanged=false;
// Independent marker so downgrading to a prior image cannot turn on its
// continuous USB mode. Pairing occupies 352..391. Only transitions write.
static constexpr int localSlot=416;
static constexpr uint32_t enabledMark=0x1641c07e;
static bool setLocal(bool on,bool persist){
    if(on&&(!net.configured||reader.locked))return false;
    if(!on){timer10.set(false,millis());net.archive.log.flush();}
    if(persist && on!=savedAuto){
        uint32_t mark=on?enabledMark:0;
        EEPROM.put(localSlot,mark);
        if(!EEPROM.commit()){
            uint32_t old=savedAuto?enabledMark:0;
            EEPROM.put(localSlot,old);
            return false;
        }
        savedAuto=on;
    }
    timer10.set(on,millis());
    return true;
}
static char cache[2][17]={};

static void row(int y,const char *str){
    char line[17]; snprintf(line,sizeof(line),"%-16.16s",str);
    if(strcmp(cache[y],line)){
        lcd.setCursor(0,y);lcd.print(line);
        memcpy(cache[y],line,sizeof(line));
    }
}
static void screen(uint32_t now){
    char a[17],b[17];
    const auto &d=heat::diag;
    const bool fresh=stats.valid && heat::LocalPoll::fresh(now,stats.last);
    const bool failed=d.seq && strcmp(d.result,"OK") && strcmp(reader.error,"Stopped");
    if(!timer10.enabled && !net.remote.running() && !reader.locked && !fresh &&
       (!failed || !d.seq || !strcmp(reader.error,"Stopped"))){
        heat::lcdReading(current,false,net.status,a,b);
        snprintf(b,sizeof(b),"%s %2.2s",current.tank<0?"Paused       ":"Paused (last)",net.status);
    }else if(failed && (current.tank<0 || now%8000>=6000)){
        snprintf(a,sizeof(a),"%s %s",reader.locked?"Locked":d.result,net.status);
        snprintf(b,sizeof(b),"RX %uB %s",d.total,d.overflow?"FIFO!":d.rise||d.fall?"edges":d.level1?"high":"low");
    }else{
        heat::lcdReading(current,fresh,net.status,a,b);
        if(current.tank<0 && !reader.armed && !net.remote.running())
            snprintf(b,sizeof(b),"No data %7.7s",net.status);
    }
    row(0,a);row(1,b);
}
static bool saveSettings(heat::Config next){
    next.magic=0x484d4302;
    if(!next.port)next.port=1883;
    next.check=next.checksum();
    if(!next.ok())return false;
    EEPROM.put(0,next);
    if(!EEPROM.commit())return false;
    cfg=next;
    return true;
}
static void usbCommand(const char *line){
    if(!strcmp(line,"HISTORY?")){
        Serial.println(net.archive.status());
    }else if(!strncmp(line,"HISTORY ",8)){
        char *end=nullptr;
        unsigned long page=strtoul(line+8,&end,10);
        if(*end||!page)Serial.println("INVALID");else net.archive.exportPage(page);
    }else if(!strncmp(line,"HA DIRECT ",10)){
        direct::Profile profile{};
        IPAddress ip;
        if(timer10.enabled||savedAuto||net.remote.running()||net.remote.setback.pending){Serial.println("BUSY");return;}
        if(!cfg.ssid[0]||!net.remote.isPaired()){Serial.println("WIFI OR PAIR REQUIRED");return;}
        if(!profile.fill(line+10)||!ip.fromString(profile.host)){Serial.println("INVALID");return;}
        net.offline();
        EEPROM.put(direct::Profile::slot,profile);
        if(!EEPROM.commit()){Serial.println("FLASH ERROR");return;}
        Serial.println("HA SAVED");Serial.flush();delay(300);rp2040.reboot();return;
    }else if(!strcmp(line,"REBOOT LOCAL")){
        net.archive.log.flush();
        Serial.println("RESTARTING");Serial.flush();delay(150);rp2040.reboot();
        return;
    }else if(!strcmp(line,"PICOHEAT?")){
        Serial.printf("PICOHEAT/2 %s %u %s\n",rp2040.getChipID(),unsigned(savedAuto),net.status);
    }else if(!strcmp(line,"NET?")){
        net.debug();
    }else if(!strcmp(line,"INFO")){
        Serial.printf("PicoHeat 1.13 up=%lu wifi=%d ip=%s broker=%s status=%s build=local10 auto=%u boot_auto=%u\n",
                      (unsigned long)millis(),int(WiFi.status()),WiFi.localIP().toString().c_str(),net.configured?cfg.host:"unset",net.status,unsigned(timer10.enabled),unsigned(savedAuto));
    }else if(!strcmp(line,"LCD?")){
        Serial.printf("LCD|%s|%s|\n",cache[0],cache[1]);
    }else if(!strcmp(line,"RX?")){
        static char buf[1024];
        heat::diag.format(buf,sizeof(buf));Serial.println(buf);
    }else if(!strcmp(line,"READ")){
        Serial.printf("COM %s %d %lu %lu %s %d %d %d %s\n",
                      timer10.enabled?"ACTIVE":reader.locked?"STOPPED":"DISABLED",
                      stats.valid?int(stats.heating):-1,(unsigned long)stats.starts,
                      (unsigned long)(stats.runtime/1000),net.status,
                      stats.valid?current.tank:-1,stats.valid?current.target:-1,
                      stats.valid?current.problems:-1,reader.error);
    }else if(!strncmp(line,"PAIR TEST ",10)){
        if(timer10.enabled||net.remote.running()||savedAuto)Serial.println("BUSY");
        else Serial.println(net.remote.provision(line+10)?"PAIRED":"PAIR FAILED");
    }else if(!strcmp(line,"START COM READ ONLY")){
        if(net.remote.running()){Serial.println("BUSY OR LOCKED");return;}
        Serial.println(setLocal(true,false)?"STARTED":"BUSY OR LOCKED");
    }else if(!strcmp(line,"LOCAL AUTO 10")){
        if(reader.locked||net.remote.running()){Serial.println("BUSY OR LOCKED");return;}
        bool ok=setLocal(true,true);
        net.remote.end(ok?"Local auto":"Save failed");
        Serial.println(ok?"LOCAL AUTO SAVED":"FLASH ERROR");
    }else if(!strcmp(line,"SAVE COM AUTOSTART")){
        if(!timer10.enabled||!stats.valid||!heat::LocalPoll::fresh(millis(),stats.last)){
            Serial.println("VALID REPLY REQUIRED");return;
        }
        Serial.println(setLocal(true,true)?"AUTOSTART SAVED":"FLASH ERROR");
    }else if(!strcmp(line,"STOP")){
        net.remote.setback.cancel();net.remote.end("USB stop");reader.stop();reader.error="Stopped";
        bool ok=setLocal(false,true);stats.valid=false;current=heat::Reading{};
        stateChanged=true;
        Serial.println(ok?"STOPPED":"FLASH ERROR - UNPLUG INTERFACE");
    }else if(!strncmp(line,"SAVE ",5)){
        heat::Config candidate{};
        if(!heat::parseConfig(line+5,candidate)||candidate.autostart){Serial.println("INVALID");return;}
        if(!setLocal(false,true)){Serial.println("FLASH ERROR");return;}
        reader.stop();stats.valid=false;net.offline();
        if(!saveSettings(candidate)){Serial.println("FLASH ERROR");return;}
        Serial.println("SAVED");Serial.flush();delay(300);rp2040.reboot();
    }else Serial.println("UNKNOWN");
}
static void handleUSB(){
    static char line[720];static size_t used=0;
    while(Serial.available()){
        const int ch=Serial.read();
        if(ch=='\n'){
            if(used && used<sizeof(line)){line[used]=0;usbCommand(line);}
            used=0;
        }else if(ch>=0 && ch!='\r' && used<sizeof(line))line[used++]=char(ch);
    }
}
void setup(){
    gpio_init(0);gpio_init(1);gpio_disable_pulls(0);gpio_disable_pulls(1);
    Serial.begin(115200);
    lcd.begin(16,2); row(0,"PicoHeat 1.13");row(1,"Pico 2 W");
    EEPROM.begin(768);EEPROM.get(0,cfg);
    if(!cfg.ok())cfg=heat::Config{};
    net.begin(cfg);
    delay(800);
    uint32_t mark=0;
    EEPROM.get(localSlot,mark);
    savedAuto=net.configured && mark==enabledMark;
    timer10.set(savedAuto,millis(),true);
}
static void runScan(bool remote){
    timer10.started(millis());
    // Leave the last valid values visible throughout the transaction.
    if(current.tank<0){
        row(0,remote?"Remote read":"Auto read 10s");
        row(1,"Checking GP1 RX");
    }
    bool ok=reader.benchRead(current,!remote);
    if(ok)net.archive.sample(current);
    reader.record(net);
    stats.sample(millis(),ok,current.heat);
    if(remote)net.remote.sampled(reader.error,reader.locked);
    else net.remote.localSample(reader.error);
    if(reader.locked)timer10.set(false,millis());
    stateChanged=true;
    displayTick=millis();screen(displayTick);
}
void loop(){
    handleUSB();
    uint32_t now=millis();
    if(stats.valid && !heat::LocalPoll::fresh(now,stats.last)){
        stats.valid=false;stateChanged=true;
    }
    if(now-displayTick>=400){displayTick=now;screen(now);}
    if(!reader.locked && !net.remote.running() && timer10.due(now))runScan(false);
    net.tick(cfg,stats,current,stateChanged,reader.locked,timer10,savedAuto);
    stateChanged=false;
    char control=net.remote.takeControl();
    if(control){
        const bool on=control=='L';
        bool ok=setLocal(on,true);
        net.remote.end(ok?(on?"Local auto":"Paused"):"Save failed");
        if(!on){reader.error="Stopped";stats.valid=false;stateChanged=true;}
        screen(millis());
    }
    if(net.remote.setback.pending){
        timer10.started(millis());
        bool ok=reader.setback(net.remote.setback,net,current);
        if(ok)net.archive.sample(current);
        stats.sample(millis(),ok,current.heat);stateChanged=true;
        if(reader.locked)timer10.set(false,millis());
        screen(millis());
    }
    if(!reader.locked && net.remote.due())runScan(true);
    delay(5);
}
