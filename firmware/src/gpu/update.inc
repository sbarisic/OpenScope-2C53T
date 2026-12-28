/* Development console, trusted USB only. A complete image must be in
 * SRAM and pass readback before replacing the guest. No external flash. */
#include "upload.h"
#define PAGE_BYTES 2048u
#define GPU_REG32(a) (*(volatile uint32_t *)(a))
#define FLASH_CTL GPU_REG32(0x40022010u)
#define STS  GPU_REG32(0x4002200cu)
#define KEYREG GPU_REG32(0x40022004u)
#define FEED GPU_REG32(0x40003000u)
#define RF __attribute__((section(".data.ramfunc"),noinline,used,noclone,optimize("no-tree-loop-distribute-patterns")))

extern char _sidata, _sdata, _edata;
#ifdef GPU_CLOCK_PROBE
static unsigned probe_crc(void)
{
    unsigned n=(uintptr_t)&_sidata-APP_BASE+(uintptr_t)&_edata-(uintptr_t)&_sdata;
    __asm__ volatile ("" ::: "memory");
    return image_crc((void*)APP_BASE,n);
}
#endif
static upload rx;
static unsigned last_update;
static void cancel_update(void) { rx=(upload){0}; }

RF static bool gpu_wait(void)
{
    unsigned t=0xffffff;
    while ((STS&1) && --t) {}
    return t && !(STS&0x14);
}

RF static bool gpu_program(unsigned a,uint16_t v)
{
    STS=0x34;
    FLASH_CTL|=1;
    *(volatile uint16_t *)a=v;
    bool ok=gpu_wait();
    FLASH_CTL&=~1u;
    return ok && *(volatile uint16_t *)a==v;
}

// The same bank-0 register sequence as fw_loader.c. Write MSP last.
// Failure blinks the backlight with power latched for MENU + RESET.
RF __attribute__((noreturn)) static void gpu_install(const uint16_t *src,unsigned size)
{
    if (size<512 || (size&3) || size>UPDATE_LIMIT ||
        APP_BASE+size>0x08080000u || (uintptr_t)src<0x20000000u ||
        (uintptr_t)src>0x20037fe0u-size) goto failed;
    if (FLASH_CTL&128) {
        KEYREG=0x45670123;
        KEYREG=0xcdef89ab;
    }
    if (FLASH_CTL&128) goto failed;
    for (unsigned off=0;off<size;off+=PAGE_BYTES) {
        FEED=0xaaaa;
        STS=0x34;
        if (!gpu_wait()) goto failed;
        FLASH_CTL|=2;
        GPU_REG32(0x40022014u)=APP_BASE+off;
        FLASH_CTL|=64;
        bool ok=gpu_wait();
        FLASH_CTL&=~2u;
        if (!ok) goto failed;
        for (unsigned i=off;i<off+PAGE_BYTES && i<size;i+=2)
            if (i>=4 && !gpu_program(APP_BASE+i,src[i/2])) goto failed;
    }
    if (!gpu_program(APP_BASE,src[0]) || !gpu_program(APP_BASE+2,src[1])) goto failed;
    FLASH_CTL|=128;
    __DSB();
    GPU_REG32(0xe000ed0c)=0x05fa0004;
    for (;;) {}
failed:
    for (;;) {
        FEED=0xaaaa;
        GPU_REG32(0x40010c0cu)^=1u<<8;
        for (volatile unsigned t=0;t<4000000;t++) {}
    }
}

static void update_command(const char *s)
{
    unsigned n;
    uint8_t *buf=update_buffer();
    if (!strcmp(s,"info")) {
        n=(uintptr_t)&_sidata-APP_BASE+(uintptr_t)&_edata-(uintptr_t)&_sdata;
        snprintf(reply,sizeof reply,"GPUFW1 %u %08x %u\n",n,image_crc((void*)APP_BASE,n),UPDATE_LIMIT);
        answer(reply);
        return;
    }
    last_update=xTaskGetTickCount();
    switch (transfer(&rx,buf,s)) {
    case FW_CANCEL: answer("OK\n"); return;
    case FW_READY: answer("READY\n"); return;
    case FW_NEXT:
        snprintf(reply,sizeof reply,"NEXT %u\n",rx.received);
        answer(reply);
        return;
    case FW_REJECT: goto reject;
    case FW_INSTALL:
        if (!usb_debug_connected() || battery_is_critical() || battery_read_mv()<3500 ||
            ((DMA1_CHANNEL1->ctrl|DMA1_CHANNEL2->ctrl|DMA2_CHANNEL1->ctrl)&1)) goto reject;
        launcher_visible=false;
        show=true;
        lcd_clear(COLOR_BLACK);
        lcd_draw_string(30,95,"Updating GPU - keep USB on",0xfd20,0);
        if (!usb_debug_raw_write((const uint8_t *)"INSTALL\n",8)) goto reject;
        if (!usb_debug_raw_drain()) goto reject;
        vTaskDelay(100);
        if (!usb_debug_connected()) goto reject;
        power_latch_on();
        __disable_irq();
        SysTick->CTRL=0;
        __DSB();
        __ISB();
        gpu_install((const uint16_t *)buf,rx.staged);
    }
reject:
    cancel_update();
    answer("ERR\n");
}
