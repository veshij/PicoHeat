// PicoHeat COM | Bench only. Direct Home Assistant MQTT.
#include <Arduino.h>
#include <WiFi.h>
#include <core_mqtt.h>
#include <LiquidCrystal.h>
#include <EEPROM.h>
#include "Version.h"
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
bool stateChanged=false;
static bool setLocal(bool on,bool persist){
    if(on&&(!net.configured||reader.locked))return false;
    if(!on){
        timer10.set(false,millis());
        heat::banks.reset();
        net.archive.log.flush();
    }
    if(persist && !timer10.save(EEPROM,on))return false;
    if(on && !timer10.enabled){
        // A manual scan may have populated the cache while paused.
        heat::banks.reset();
        timer10.set(true,millis());
    }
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
    const bool fresh=heat::LocalPoll::current(stats,now);
    const bool failed=d.seq && strcmp(d.result,"OK") && strcmp(reader.error,"Stopped");
    if(!timer10.enabled && !net.remote.running() && !reader.locked && !fresh && !failed){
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
static void usbCommand(const char *line){
    if(!strcmp(line,"HISTORY?")){
        Serial.println(net.archive.status());
    }else if(!strncmp(line,"HISTORY ",8)){
        char *end=nullptr;
        unsigned long page=strtoul(line+8,&end,10);
        if(*end||!page)Serial.println("INVALID");else net.archive.exportPage(page);
    }else if(!strcmp(line,"REBOOT LOCAL")){
        net.archive.log.flush();
        Serial.println("RESTARTING");Serial.flush();delay(150);rp2040.reboot();
        return;
    }else if(!strcmp(line,"PICOHEAT?")){
        Serial.printf("PICOHEAT/2 %s %u %s\n",rp2040.getChipID(),unsigned(timer10.saved),heat::profileFault?"RECOVERY":net.status);
    }else if(!strcmp(line,"STOP")){
        net.remote.stop("USB stop");reader.stop();reader.error="Stopped";
        bool ok=setLocal(false,true);stats.valid=false;current=heat::Reading{};
        stateChanged=true;
        Serial.println(ok?"STOPPED":"FLASH ERROR - UNPLUG INTERFACE");
    }else if(heat::profileFault){
        Serial.println("FLASH ERROR - REBOOT REQUIRED");
    }else if(!strncmp(line,"HA DIRECT ",10)){
        direct::Profile profile{};
        IPAddress ip;
        if(timer10.enabled||timer10.saved||net.remote.running()||net.remote.setback.pending){Serial.println("BUSY");return;}
        if(!cfg.ssid[0]||!net.remote.isPaired()){Serial.println("WIFI OR PAIR REQUIRED");return;}
        if(!profile.fill(line+10)||!ip.fromString(profile.host)){Serial.println("INVALID");return;}
        net.offline();
        if(!heat::saveRecord<direct::Profile::slot>(EEPROM,profile)){
            Serial.println("FLASH ERROR - REBOOT REQUIRED");return;
        }
        Serial.println("HA SAVED");Serial.flush();delay(300);rp2040.reboot();return;
    }else if(!strcmp(line,"NET?")){
        net.debug();
    }else if(!strcmp(line,"INFO")){
        Serial.printf("PicoHeat " PICOHEAT_VERSION " up=%lu wifi=%d ip=%s broker=%s wifi_saved=%u broker_saved=%u status=%s build=" PICOHEAT_BUILD " read_only=%u auto=%u boot_auto=%u\n",
                      (unsigned long)millis(),int(WiFi.status()),WiFi.localIP().toString().c_str(),net.brokerHost(),
                      unsigned(cfg.ssid[0]!=0),unsigned(net.brokerStored),net.status,unsigned(net.remote.readsOnly()),unsigned(timer10.enabled),unsigned(timer10.saved));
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
        if(timer10.enabled||net.remote.running()||timer10.saved)Serial.println("BUSY");
        else if(net.remote.provision(line+10)){
            // The previous session may lack the signed command subscription.
            if(net.configured)net.offline();
            Serial.println("PAIRED");
        }
        else if(heat::profileFault){net.offline();Serial.println("FLASH ERROR - REBOOT REQUIRED");}
        else Serial.println("PAIR FAILED");
    }else if(!strcmp(line,"START COM READ ONLY") || !strcmp(line,"LOCAL AUTO 10")){
        if(!net.configured){Serial.println("PROFILE REQUIRED");return;}
        if(reader.locked||net.remote.running()){Serial.println("BUSY OR LOCKED");return;}
        const bool temporary=!strcmp(line,"START COM READ ONLY");
        if(!setLocal(true,!temporary)){Serial.println("FLASH ERROR");return;}
        if(temporary)net.remote.restrictToReads();
        else net.remote.end("Local auto");
        Serial.println(temporary?"STARTED":"LOCAL AUTO SAVED");
    }else if(!strcmp(line,"SAVE COM AUTOSTART")){
        if(!timer10.enabled||!heat::LocalPoll::current(stats,millis())){
            Serial.println("VALID REPLY REQUIRED");return;
        }
        Serial.println(setLocal(true,true)?"AUTOSTART SAVED":"FLASH ERROR");
    }else if(!strncmp(line,"SAVE ",5)){
        heat::Config candidate{};
        if(!heat::parseConfig(line+5,candidate)||candidate.autostart){Serial.println("INVALID");return;}
        if(!setLocal(false,true)){Serial.println("FLASH ERROR");return;}
        reader.stop();stats.valid=false;net.offline();
        if(!heat::saveRecord<0>(EEPROM,candidate)){Serial.println("FLASH ERROR - REBOOT REQUIRED");return;}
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
    lcd.begin(16,2); row(0,"PicoHeat " PICOHEAT_VERSION);row(1,"Pico 2 W");
    EEPROM.begin(heat::settingsBytes);EEPROM.get(0,cfg);
    if(!cfg.ok())cfg=heat::Config{};
    net.begin(cfg);
    delay(800);
    timer10.boot(EEPROM,net.configured,millis());
}
static void finishSample(bool ok){
    if(ok){
        net.remote.setback.observe(current,heat::banks.values(heat::Settings));
        net.archive.sample(current);
    }
    stats.sample(millis(),ok,current.heat);
    if(reader.locked)timer10.set(false,millis());
    stateChanged=true;
    displayTick=millis();
    screen(displayTick);
}
static void runScan(bool remote){
    timer10.started(millis());
    // Leave the last valid values visible throughout the transaction.
    if(current.tank<0){
        row(0,remote?"Remote read":"Auto read 10s");
        row(1,"Checking GP1 RX");
    }
    bool ok=reader.benchRead(current,!remote);
    reader.record(net);
    if(remote)net.remote.sampled(reader.error,reader.locked);
    else net.remote.localSample(reader.error);
    finishSample(ok);
}
void loop(){
    handleUSB();
    if(heat::profileFault){row(0,"Profile error");row(1,"Reboot required");delay(10);return;}
    uint32_t now=millis();
    if(stats.valid && !heat::LocalPoll::fresh(now,stats.last)){
        stats.valid=false;stateChanged=true;
    }
    if(now-displayTick>=400){displayTick=now;screen(now);}
    if(!reader.locked && !net.remote.running() && timer10.due(now))runScan(false);
    net.tick(cfg,stats,current,stateChanged,reader.locked,timer10);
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
        finishSample(reader.setback(net.remote.setback,net,current));
    }
    if(!reader.locked && net.remote.due())runScan(true);
    delay(5);
}
