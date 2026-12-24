#pragma once
// Stub used only by remote.cpp, never by the target build.
struct Memory {
    template<class T>void get(int,T &){}
    template<class T>void put(int,const T &){}
    bool commit(){return true;}
};
inline Memory EEPROM;
