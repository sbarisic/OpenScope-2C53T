#pragma once
#include "awg.h"
#include "fw_slots.h"
enum { AW_SLOTS=16, AW_NAME=12, AW_BANK=5*4096 };
enum { AW_INFO, AW_LOAD, AW_SAVE, AW_DELETE, AW_RENAME };
const char *aw_store(unsigned op,unsigned index,aw_program *p,char name[AW_NAME],unsigned *used);
bool aw_library_busy(void);
bool aw_flash_change(uint32_t address,const void *data,unsigned len);
