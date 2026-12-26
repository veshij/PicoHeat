#pragma once
// Network tests run without a usable flash partition.
constexpr unsigned FLASH_PAGE_SIZE=256,FLASH_SECTOR_SIZE=4096,XIP_BASE=0;
extern "C" {inline uint8_t _FS_start=0,_FS_end=0;}
inline void flash_range_program(unsigned,const uint8_t*,unsigned){assert(false);}
inline void flash_range_erase(unsigned,unsigned){assert(false);}
inline void noInterrupts(){}
inline void interrupts(){}
