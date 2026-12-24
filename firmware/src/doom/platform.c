#include "platform.h"
#include "packed_game.h"
#include "gpu_bus.h"
#include "gpu.h"
#include "at32f403a_407.h"
#include "at32f403a_407_clock.h"
#include "FreeRTOS.h"
#include "task.h"
#include "button_scan.h"
#include "usb_debug.h"
#include "dfu_boot.h"
#include "watchdog.h"
#include "power.h"
#include "fault.h"
#include "lcd.h"
#include "flash_fs.h"
#include "pwm_audio.h"
#include "doom_iwad.h"

extern void D_DoomMain(void);
static QueueHandle_t buttons;
void delay_ms(uint32_t ms) {
    while (ms--) {
        watchdog_feed();
        for (volatile uint32_t i = 0; i < system_core_clock / 10000; i++) __NOP();
    }
}

void game_cache_guard(uint32_t addr, uint32_t len) {
    /* The upstream 512 KiB cache includes the 2 KiB startup page.
       Bank 2 is usable only up to the guest linker's settings boundary. */
    if (!len || addr < 0x08080000u || addr >= 0x080ff800u || len > 0x080ff800u - addr)
        game_fail("Level cache full");
}

void vApplicationMallocFailedHook(void) { fault_display("Allocation", "Out of RAM"); for (;;) {} }
void vApplicationStackOverflowHook(TaskHandle_t task, char *name) { fault_display("Stack",name); for (;;) {} }

static void play(void *arg) {
    button_scan_init(buttons);
    button_scan_start();
    usb_debug_raw_attach();
    if ((USD->eopb0 & 255) != 0xfe) game_fail("224K SRAM required");
    if (flash_fs_init() != FLASH_FS_OK) game_fail("SPI unavailable");
    pwm_audio_init();
    if ((uintptr_t)arg == POWER_BOOT_CHARGE) {
        lcd_draw_string(24,92,"USB   Press POWER to play",COLOR_WHITE,COLOR_BLACK);
        while (!power_button_held()) {
            watchdog_feed();
            game_shell();
            vTaskDelay(5);
        }
        power_latch_on();
    }
    game_start();
    D_DoomMain();
    game_fail("Engine stopped");
}

int main(void) {
    power_boot_t mode = power_boot_decide();
    SCB->VTOR = FLASH_BASE | 0x7000;
    dfu_check_magic();
    wdt_counter_reload();
    fault_init();
    system_clock_config();
    /* See OpenScope main.c and the AT32 XMC pin mux. The power latch must
       survive LCD init. The optional rasterizer starts later. Leave the DAC unused. */
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOD_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOE_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_XMC_PERIPH_CLOCK, TRUE);
    GPIOB->cfghr = (GPIOB->cfghr & ~15u) | 3u;
    GPIOB->clr = 1u << 8;
    lcd_init();
    lcd_clear(COLOR_BLACK);
    GPIOB->scr = 1u << 8;
    usb_debug_init();
    buttons = xQueueCreate(15, sizeof(key_event_t));
    if (!buttons || xTaskCreate(play,"game",4096,(void *)(uintptr_t)mode,2,NULL) != pdPASS)
        vApplicationMallocFailedHook();
    vTaskStartScheduler();
    for (;;) {}
}

#include "store.h"
#include "fw_loader.h"
#include <stdio.h>
#include <string.h>

extern uint8_t doom_framebuffer[];
static uint16_t held, edges, blocked;
static bool in_shell;
static uint32_t last, clock35, fraction, last_frame;
uint32_t frames, ticks, underruns, worst_ms;
bool low_detail, game_fast_reads;

void game_reset_clock(void) { last=last_frame=xTaskGetTickCount(); fraction=0; }
unsigned game_time(void) {
    uint32_t now=xTaskGetTickCount();
    uint32_t ms=now-last;
    last=now;
    /* 35/1000, carried across wrap. Exclude long blocking map loads. */
    if(ms>250) game_lost_time(ms-1);
    fraction+=35*(ms>250?1:ms);
    clock35+=fraction/1000;
    fraction%=1000;
    return clock35;
}
void game_video(void) { frames++; game_sample_frame(xTaskGetTickCount()); }
void game_frame(void) {
    uint32_t now=xTaskGetTickCount();
    if(now-last_frame>worst_ms) worst_ms=now-last_frame;
    last_frame=now;

    game_service();
    game_options();
}

void game_input(void) {
    key_event_t e;
    if(button_scan_recover(&held)) { blocked=held; edges=0; }
    while(xQueueReceive(buttons,&e,0)==pdTRUE) {
        blocked &= e.held;
        edges |= e.held & ~held & ~blocked;
        held=e.held;
    }
    static bool released, timing;
    static uint32_t start;
    if(!(held&KEY(BTN_POWER))) { released=true; timing=false; }
    else if(released) {
        if(button_scan_power_pair()) { pwm_audio_stop(); dfu_request_reboot(); }
        if(!timing) { timing=true; start=xTaskGetTickCount(); }
        if(xTaskGetTickCount()-start>=3000) { pwm_audio_stop(); power_off(); }
    }
}

uint16_t game_buttons(bool in_menu) {
    static bool menu;
    game_input();
    if(menu!=in_menu) { blocked|=held; edges=0; menu=in_menu; }
    uint16_t down=(held & ~blocked)|edges;
    uint16_t press=edges;
    edges=0;
    /* The numerical key codes come from the pinned doomdef.h. Latch taps
       across 35 Hz ticks. Only movement and attack are continuous. */
    uint16_t m=0;
    if(down&KEY(BTN_UP)) m|=1<<6;
    if(down&KEY(BTN_DOWN)) m|=1<<7;
    if(down&KEY(BTN_LEFT)) m|=1<<8;
    if(down&KEY(BTN_RIGHT)) m|=1<<9;
    if(press&KEY(BTN_MENU)) m|=1<<12;
    if(menu) {
        if(press&KEY(BTN_OK)) m|=1<<2;
    } else {
        if(down&KEY(BTN_PRM)) m|=1<<2;
        if(press&KEY(BTN_OK)) m|=1<<3;
        if(press&KEY(BTN_TRIGGER)) m|=1<<4;
        if(press&KEY(BTN_SELECT)) m|=1<<5;
        if(down&KEY(BTN_CH1)) m|=1<<10;
        if(down&KEY(BTN_CH2)) m|=1<<11;
        if(press&KEY(BTN_MOVE)) m|=1<<13;
        if(press&KEY(BTN_AUTO)) game_action(1);
        if(press&KEY(BTN_SAVE)) game_action(2);
    }
    return m;
}

void game_service(void) {
    watchdog_feed();
    game_input();
    game_shell();
}

static void reply(const char *text) {
    size_t n=strlen(text);
    // End ASCII replies with a short CDC packet. Preserve every byte
    // of the line, including headers followed by binary dump data.
    if(n && !(n%64)) {
        usb_debug_raw_write((const uint8_t *)text,n-1);
        text+=n-1;
        n=1;
    }
    usb_debug_raw_write((const uint8_t *)text,n);
}
static void status(void) {
    char msg[186];
    snprintf(msg,sizeof msg,"fwload: IDLE slot=a 0/0 crc=00000000 err=NONE\r\n"
       "cache:  A=%lu/%08lX B=%lu/%08lX\r\n",fw_loader_slot_size(0),fw_loader_slot_crc(0),
       fw_loader_slot_size(1),fw_loader_slot_crc(1));
    reply(msg);
}
static void dispatch(char *line) {
    char msg[256],end;
#ifdef DOOM_GPU
#ifdef DOOM_LINK
    if (!strcmp(line,"gpu slow")) {
        if(!in_shell && frames && game_idle() && gpu_test_slow()) {
            reply("OK reboot\r\n");
            vTaskDelay(100);
            NVIC_SystemReset();
        }
        reply("ERR slow\r\n");
        return;
    }
    if (!strcmp(line,"link")) {
        snprintf(msg,sizeof msg,"link=2 render=%u fallback=%u pairs=%u saved=%u polls=%u packed=%u deciMHz=%u first=%u detail=%08lX prior=%08lX overlap=%u forwarded=%u hwcrc=%u\r\n",
            gpu_rate,gpu_fallback,gpu_pairs,gpu_saved,gpu_polls,packed_active(),gpu_measured,gpu_first_rate,
            (unsigned long)gpu_fault_detail,(unsigned long)gpu_first_fault,gpu_overlap,gpu_forwarded,gpu_hwcrc);
        reply(msg);
        return;
    }
#endif
    if (!strcmp(line,"profile")) {
        gpu_profile_report(msg,sizeof msg);
        reply(msg);
        return;
    }
    if (!strcmp(line,"perf")) {
        snprintf(msg,sizeof msg,"dma=%u reads=%u bytes=%u hits=%u cycles=%u\r\n",
                 wad_enabled(),wad_reads,wad_bytes,wad_hits,wad_cycles);
        reply(msg);
        return;
    }
    if (!strcmp(line,"gpu") || !strcmp(line,"gpu check") || !strcmp(line,"gpu cpu") || !strcmp(line,"gpu auto")) {
        if (line[3]) gpu_mode(line[4]=='a'?1:line[5]=='h'?2:0);
        gpu_report(msg,sizeof msg);
        reply(msg);
        return;
    }
#endif
    unsigned long a,b,c;
    uint8_t *work=doom_framebuffer;
    if(!strcmp(line,"version")) { reply("OpenScope Doom E1\r\nBuild: " __DATE__ " " __TIME__ "\r\n"); return; }
    if(!strcmp(line,"fwstat")) { status(); return; }
    if(!strcmp(line,"panel")) {
        /* Only dispatch between frames. Each register read invalidates
           the window cache so the next blit reissues CASET and RASET. */
        unsigned mad=lcd_read_register(0x0b,1);
        unsigned fmt=lcd_read_register(0x0c,1);
        unsigned scan=lcd_read_register(0x45,2);
        snprintf(msg,sizeof msg,"panel madctl=%02X colmod=%02X scan=%u pd11=%lX pd6=%lX\r\n",
            mad,fmt,scan,(unsigned long)((GPIOD->cfghr>>12)&15),
            (unsigned long)((GPIOD->cfglr>>24)&15));
        reply(msg);
        return;
    }
    if(!strcmp(line,"stats")) {
        snprintf(msg,sizeof msg,"ticks=%lu frames=%lu worst_ms=%lu heap=%lu stack_words=%lu audio_late=%lu fast=%u\r\n",
            ticks,frames,worst_ms,(unsigned long)xPortGetMinimumEverFreeHeapSize(),
            (unsigned long)uxTaskGetStackHighWaterMark(NULL),underruns,game_fast_reads);
        reply(msg); return;
    }
    if(!in_shell && frames && sscanf(line,"route %lu %lu %lu%c",&a,&b,&c,&end)==3 && a<=1 && b<=1 && c<=1) {
        reply(game_benchmark_run(a,b?15:0,15,c)?"OK\r\n":"ERR start from title\r\n");
        return;
    }
    /* One busy pass at temporary slider levels. The benchmark restores
       the original levels and detail without writing preferences. */
    if(!in_shell && frames && sscanf(line,"mixrun %lu %lu%c",&a,&b,&end)==2 && a<=15 && b<=15) {
        reply(game_benchmark_run(true,a,b,0)?"OK\r\n":"ERR start from title\r\n");
        return;
    }
    if(!strcmp(line,"mixstat")) {
        game_mix_report(msg,sizeof msg);
        reply(msg);
        return;
    }
    if(!in_shell && frames && !strcmp(line,"benchstat")) {
        game_report(msg,sizeof msg);
        reply(msg);
        return;
    }
    if(!in_shell && frames && (!strcmp(line,"bench high") || !strcmp(line,"bench low"))) {
        reply(game_benchmark(line[6]=='l')?"OK\r\n":"ERR start from title\r\n");
        return;
    }
    if(!strcmp(line,"maint")) {
        reply("READY\r\n");
        if(!in_shell) game_fail("USB maintenance");
        return;
    }
    if(!in_shell) { reply("ERR maintenance required\r\n"); return; }
    bool ok=false;
    if(!strcmp(line,"fwswap a")||!strcmp(line,"fwswap b")) {
        fw_loader_attach_scratch(work,4096);
        fw_loader_install_slot(line[7]-'a');
    } else if(!strcmp(line,"restart")) NVIC_SystemReset();
    else if(sscanf(line,"checksum %lu %lu%c",&a,&b,&end)==2 && b &&
            a<0x1000000 && b<=0x1000000-a) {
        uint32_t sum=0;
        while(b) {
            unsigned n=b>SECTOR?SECTOR:b;
            if(!game_get(a,work,n)) { reply("ERR read\r\n"); return; }
            sum=game_crc(sum,work,n);
            watchdog_feed();
            b-=n;
            a+=n;
        }
        snprintf(msg,sizeof msg,"CRC %08lX\r\n",sum);
        reply(msg);
        return;
    }
    else if(!strcmp(line,"alloc")) ok=game_allocate(work);
    else if(sscanf(line,"repair %lx%c",&a,&end)==1) ok=game_repair(work,a);
    else if(sscanf(line,"begin %lu %lx%c",&a,&b,&end)==2) ok=game_begin(a,b);
    else if(sscanf(line,"replace %lx %lu %lx%c",&a,&b,&c,&end)==3) ok=game_replace(a,b,c);
    else if(sscanf(line,"reuse %lu %lu %lx%c",&a,&b,&c,&end)==3) ok=game_resume(a,b,c);
    else if(sscanf(line,"block %lu %lu %lx%c",&a,&b,&c,&end)==3 && b && b<=SECTOR) {
        reply("DATA\r\n");
        unsigned got=0;
        TickType_t start=xTaskGetTickCount();
        while(got<b && xTaskGetTickCount()-start<3000) {
            uint16_t n=usb_debug_raw_read(work+got);
            if(n>b-got) break;
            got+=n;
            watchdog_feed();
        }
        ok=got==b && game_chunk(a,work,b,c);
    } else if(!strcmp(line,"commit")) ok=game_commit();
    else if(!strcmp(line,"verify")) {
        game_file_t file;
        if(game_mount() && game_check(&file,work)) {
            snprintf(msg,sizeof msg,"FILE %lu %08lX\r\n",file.size,file.crc);
            reply(msg); return;
        }
    } else if(sscanf(line,"flash dump %lu %lu%c",&a,&b,&end)==2 &&
              b && b<=SECTOR && game_get(a,work,b)) {
        snprintf(msg,sizeof msg,"FLASHDUMP %lu\r\n",b);
        reply(msg);
        usb_debug_raw_write(work,b);
        return;
    }
    reply(ok?"OK\r\n":"ERR\r\n");
}

void game_shell(void) {
    static char line[80];
    static unsigned used;
    uint8_t buf[64];
    unsigned n=usb_debug_raw_read(buf);
    for(unsigned i=0;i<n;i++) {
        if(buf[i]=='\r'||buf[i]=='\n') {
            if(used && used<sizeof line) {
                line[used]=0;
                used=0;
                dispatch(line);
            }
            used=0;
        } else if(used<sizeof line) {
            if(buf[i]<32 || buf[i]>126) used=sizeof line;
            else line[used++]=buf[i];
        }
    }
}

void game_fail(const char *msg) {
    gpu_sync();
    pwm_audio_stop();
    in_shell=true;
    game_fast_reads=false;
    lcd_clear(COLOR_BLACK);
    lcd_draw_string(14,32,"OpenScope   /   E1",COLOR_WHITE,COLOR_BLACK);
    lcd_draw_string(14,88,msg,COLOR_YELLOW,COLOR_BLACK);
    lcd_draw_string(14,142,"USB maintenance ready",COLOR_CYAN,COLOR_BLACK);
    for(;;) { game_service(); vTaskDelay(1); }
}
void game_start(void) {
    for(int i=0;i<60;i++) { game_service(); vTaskDelay(2); }
    if(held&KEY(BTN_SELECT)) game_fail("SELECT held");
    edges=0;
    game_file_t file;
    lcd_draw_string(14,90,"Checking game data...",COLOR_WHITE,COLOR_BLACK);
    if(!game_mount()) game_fail("Install Episode 1 via USB");
    game_fast_reads=true;
#ifdef DOOM_GPU
    wad_accelerate(true);
    if (!game_check(&file,doom_framebuffer)) {
        wad_accelerate(false);
        if (!game_check(&file,doom_framebuffer)) game_fail("WAD checksum error");
    }
#else
    if(!game_check(&file,doom_framebuffer)) {
        game_fast_reads=false;
        if(!game_check(&file,doom_framebuffer)) game_fail("Install Episode 1 via USB");
    }
#endif
    if(!packed_open(file,&file)) game_fail("Game package error");
    game_identity(file.crc);
    gpu_boot();
    doom_iwad_configure(GAME,file.size);
    if(!doom_iwad_validate()) game_fail("WAD failed validation");
    lcd_clear(COLOR_BLACK);
    game_reset_clock();
}
