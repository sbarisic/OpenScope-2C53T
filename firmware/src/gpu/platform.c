#include "bench.h"
#include "presets.h"
#include "console.h"
#include "engine.h"
#include "buzzer_pwm.h"
#include "battery.h"
#include "keys.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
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
#ifdef GPU_MANAGED
#include "rs3_boot.h"
#endif
static QueueHandle_t buttons;
void delay_ms(uint32_t ms) {
    while (ms--) {
        watchdog_feed();
        for (volatile uint32_t i = 0; i < system_core_clock / 10000; i++) __NOP();
    }
}

void vApplicationMallocFailedHook(void) { fault_display("Allocation", "Out of RAM"); for (;;) {} }
void vApplicationStackOverflowHook(TaskHandle_t task, char *name) { fault_display("Stack",name); for (;;) {} }

static void bench(void *arg);

int main(void) {
#ifdef GPU_MANAGED
    /* The fixed manager has already latched PC9 and consumed the reset cause. */
    power_boot_t mode = (power_boot_t)RS3_STATE->power;
    SCB->VTOR = RS_BASE_0;
#else
    power_boot_t mode = power_boot_decide();
    SCB->VTOR = FLASH_BASE | 0x7000;
#endif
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
    CoreDebug->DEMCR|=CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT=0;
    DWT->CTRL|=1;
    lcd_init();
    lcd_clear(COLOR_BLACK);
    GPIOB->scr = 1u << 8;
    watchdog_init();
    usb_debug_init();
    buttons = xQueueCreate(15, sizeof(key_event_t));
    if (!buttons || xTaskCreate(bench,"gpu",4096,(void *)(uintptr_t)mode,2,NULL) != pdPASS)
        vApplicationMallocFailedHook();
    vTaskStartScheduler();
    for (;;) {}
}


#include "play.inc"
#ifdef GPU_MANAGED
#include "arcade.inc"
#else
#include "update.inc"
#endif
#include "clock.inc"

static void menu(void);
#include "session.inc"
#include "launcher.inc"
static void menu(void)
{
    if (!lab) {launcher();return;}
    launcher_visible=false;
    lcd_clear(COLOR_BLACK);
    lcd_draw_string(14,12,"GPU  /  Display test",0xfd20,0);
    snprintf(reply,sizeof reply,"Path   %-8s    %u kHz",paths[selected],(HZ/4000)>>br);
    lcd_draw_string(14,45,reply,0xffff,0);
    snprintf(reply,sizeof reply,"Pattern %u     Frames %u",pattern,run.frames);
    lcd_draw_string(14,71,reply,0xffff,0);
    unsigned ms=run.hz?run.cycles/(run.hz/1000):0;
    snprintf(reply,sizeof reply,"%u fps    %u groups/s",ms?run.frames*1000/ms:0,
             ms?(unsigned)((uint64_t)run.work*1000/ms):0);
    lcd_draw_string(14,97,reply,0xffff,0);
    snprintf(reply,sizeof reply,"Boot %u    Error %u    %u mV",fault,run.error,battery_read_mv());
    lcd_draw_string(14,123,reply,(fault||run.error)?0xf800:0x07e0,0);
    lcd_draw_string(14,142,"CH1 Race   CH2 Island",0xfd20,0);
    lcd_draw_string(14,160,"Arrows  Path / Speed",0xffff,0);
    lcd_draw_string(14,182,"MOVE Pattern  OK Stress",0xffff,0);
    lcd_draw_string(14,204,"MENU Stop     POWER Exit",0xffff,0);
    show=false;
}

static void bench(void *arg)
{
    battery_adc_init();
    button_scan_init(buttons);
    usb_debug_raw_attach();
    if ((uintptr_t)arg==POWER_BOOT_CHARGE) {
        lcd_draw_string(24,92,"USB   Press POWER",COLOR_WHITE,COLOR_BLACK);
        while (!power_button_held()) {
            watchdog_feed();
            vTaskDelay(5);
        }
        power_latch_on();
    }
    // Start the scanner after the wake key. Its release gate must see
    // POWER go high before the launcher can receive a new shutdown edge.
    button_scan_start();
    fault=(USD->eopb0&255)==0xfe?configure():4;
#ifdef GPU_MANAGED
    if (RS3_STATE->trial) arcade_trial();
#endif
    unsigned last=xTaskGetTickCount();
    for (;;) {
        watchdog_feed();
        unsigned now=xTaskGetTickCount();
        if (now-last>=1000) {
            unsigned dt=(now-last)/1000;
#ifdef GPU_CLOCK_PROBE
            // A synchronous probe can delay this handoff. Give the next
            // ADC window a full second instead of catching up in a fraction.
            last=now;
#else
            last+=dt*1000;
#endif
            battery_update(dt);
            if (launcher_visible && !active && !lab) show=true;
            if (battery_shutdown_due()) power_off();
            battery_info_t sample=battery_info();
            check_power(sample.mv,sample.low,sample.state==BAT_CHARGING);
        }
        key_event_t e;
        uint16_t recovered;
        if (button_scan_recover(&recovered)) {
            mask=recovered;
            swallowed&=mask|synthetic;
            action=0;
            event_pending=false;
        }
        while (xQueueReceive(buttons,&e,0)==pdTRUE) physical_event(e);
        session_step(now);
    }
}

// The instrument's optional display profiler is not linked in the benchmark.
void drawstat_task_in(void *tcb) { (void)tcb; }
void drawstat_task_out(void *tcb) { (void)tcb; }
