/* Exercise the radio writer with a single-program-per-word OSC2 page. */
#include <assert.h>
#include <stdio.h>
#include "audio_record.h"
#include "profile_record.h"

#define RESIDENT
#define SDR_GUEST
#define STARTUP_PAGE_WORDS 64u
#define STARTUP_SETTINGS_ADDR 0x080ff800u
#define STARTUP_SETTINGS_MAGIC 0x3243534fu
#define STARTUP_SETTINGS_VERSION 1u
#define STARTUP_MODE_DEFAULT 0u
#define PREF_WORDS (AUDIO_WORDS+3)
#define FLASH_OPERATE_DONE 0

static uint32_t startup_page[STARTUP_PAGE_WORDS];
static unsigned writes,fail_at;
static bool unlocked,suspended;
static void flash_bank2_unlock(void) {assert(suspended && !unlocked);unlocked=true;}
static void flash_bank2_lock(void) {assert(unlocked);unlocked=false;}
static void vTaskSuspendAll(void) {assert(!suspended);suspended=true;}
static void xTaskResumeAll(void) {assert(!unlocked && suspended);suspended=false;}
static uint32_t startup_settings_checksum(unsigned mode)
{
    return STARTUP_SETTINGS_MAGIC ^ STARTUP_SETTINGS_VERSION ^ mode ^ 0x5A5AA5A5u;
}
static bool startup_record_valid(void)
{
    return startup_page[0]==STARTUP_SETTINGS_MAGIC && startup_page[1]==1 &&
           startup_page[2]<2 && startup_page[3]==startup_settings_checksum(startup_page[2]);
}
static int flash_word_program(unsigned addr,uint32_t v)
{
    unsigned i=(addr-STARTUP_SETTINGS_ADDR)/4;
    assert(unlocked && i<STARTUP_PAGE_WORDS && startup_page[i]==UINT32_MAX);
    if (++writes==fail_at) return 1;
    startup_page[i]=v;
    return 0;
}
#include "menu_store.inc"

int main(void)
{
    for (unsigned cut=1;cut<=7;cut++) {
        memset(startup_page,255,sizeof startup_page);
        writes=0;fail_at=cut;
        assert(!menu_pref_save(PREF_RADIO,3) && !suspended && !unlocked);
        assert(menu_pref_read(PREF_RADIO)==UINT32_MAX);
        if (cut!=1 && cut!=5) assert(!menu_pref_save(PREF_RADIO,4) && writes==cut);
    }
    memset(startup_page,255,sizeof startup_page);
    writes=fail_at=0;
    assert(menu_pref_save(PREF_RADIO,3) && writes==7);
    assert(menu_pref_save(PREF_RADIO,3) && writes==7);
    assert(menu_pref_save(PREF_SCOPE,7) && menu_pref_save(PREF_RADIO,8));
    assert(menu_pref_read(PREF_RADIO)==8 && menu_pref_read(PREF_SCOPE)==7);
    unsigned i=15;
#ifdef RS3
    assert(menu_pref_read(PREF_BOOT)==UINT32_MAX);
    assert(!menu_pref_save(PREF_BOOT,4));
    for(unsigned choice=0;choice<4;choice++) {
        assert(menu_pref_save(PREF_BOOT,choice));
        assert(menu_pref_read(PREF_BOOT)==choice);
        assert(menu_pref_read(PREF_RADIO)==8 && menu_pref_read(PREF_SCOPE)==7);
        i+=3;
    }
#endif
    startup_page[i]=GUARD_V2;
    startup_page[i+1]=0x80000000u | (100u<<16) | 100;
    startup_page[i+2]=guard_v2_check(startup_page[i+1]);
    unsigned n=0;
    while (menu_pref_save(PREF_RADIO,n%2)) n++;
    assert(n==(STARTUP_PAGE_WORDS-i-3-PREF_WORDS)/3);
#ifdef RS3
    assert(!menu_pref_save(PREF_BOOT,0) && menu_pref_read(PREF_BOOT)==3);
#endif
    for (unsigned j=STARTUP_PAGE_WORDS-PREF_WORDS;j<STARTUP_PAGE_WORDS;j++)
        assert(startup_page[j]==UINT32_MAX);
    memset(startup_page,255,sizeof startup_page);
    startup_page[61]=0;
    assert(!menu_pref_save(PREF_RADIO,3) && startup_page[0]==UINT32_MAX);
    puts("PASS radio preferences, first save, torn writes, shared log, interlock reserve");
}
