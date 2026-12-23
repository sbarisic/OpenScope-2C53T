#pragma once
#define FLASH_FS_OK 0
#define watchdog_feed() ((void)0)
int flash_fs_raw_sector_erase(uint32_t);
int flash_fs_raw_program(uint32_t,const void *,unsigned);
int flash_fs_raw_read_bytes(uint32_t,void *,unsigned);
