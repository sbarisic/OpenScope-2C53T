/* Standalone CAN image. Only the reader owns SPI3 once the scheduler
 * starts. The 520-byte bank IRQ wakes that task even on an idle bus. */
#include "power_prompt.h"
#include "buzzer_pwm.h"
static QueueHandle_t can_keys;
extern void rs3_can_console(void *);
static void can_reader(void *arg)
{
    for (;;) cl_poll();
}
static void can_display(void *arg)
{
    button_scan_init(can_keys);
    button_scan_start();
    unsigned last=0,painted=0;
    uint16_t held=0;
    power_prompt_t shutdown={0};
    for (;;) {
        unsigned now=xTaskGetTickCount();
        key_event_t e;
        if(button_scan_recover(&held)) shutdown=(power_prompt_t){0};
        while(xQueueReceive(can_keys,&e,0)==pdTRUE) {
            uint16_t pressed=e.held & ~held;
            held=e.held;
            if(e.tap || e.blocked) continue;
            if(shutdown.open || pressed==(1u<<BTN_POWER)) {
                if(power_prompt_step(&shutdown,&e,now,false)) power_off();
                if(!shutdown.open) cl_ui_invalidate();
            } else if(pressed && pressed==held && !(held&(held-1))) cl_key(__builtin_ctz(held));
        }
        if(shutdown.open && power_prompt_step(&shutdown,NULL,now,power_button_held())) power_off();
        unsigned periods=(now-last)/pdMS_TO_TICKS(1000);
        if(periods) {
            last+=periods*pdMS_TO_TICKS(1000);
            battery_update(periods);
            if(battery_shutdown_due()) power_off();
        }
        unsigned prompt=power_prompt_view(&shutdown,now);
        if(prompt && prompt!=painted) power_dialog_draw(prompt,painted);
        if(!prompt) cl_draw();
        painted=prompt;
        if(rs_testing()) {
            cm_session *s=cl_session;
            rs_health(s && cl_state==CL_RUN && s->packed+s->encoded>=4 && !s->bad_run);
        }
        wdt_counter_reload();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
static void can_start(void)
{
    current_mode=MODE_SETTINGS;
    CoreDebug->DEMCR|=CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL|=DWT_CTRL_CYCCNTENA_Msk;
    lcd_clear(0);
    GPIOB->scr=1u<<8;
    (void)flash_fs_init();
    (void)flash_fs_load_factory_cal();
    usb_debug_init();
    if(stream_boot_image()!=IMAGE_CAN) rs_reset(RS_CAN_RETURN);
    fpga_init();
    settings_store_init();
    buzzer_pwm_init();
    if(!stream_check_boot(false)) rs_reset(RS_CAN_RETURN);
    cl_enter();
    can_keys=xQueueCreate(16,sizeof(key_event_t));
    if(!can_keys || !cl_active() ||
       xTaskCreate(can_reader,"can",1024,NULL,4,NULL)!=pdPASS ||
       xTaskCreate(can_display,"display",1536,NULL,2,NULL)!=pdPASS ||
       xTaskCreate(rs3_can_console,"usb",1024,NULL,2,NULL)!=pdPASS)
        rs_reset(RS_CAN_RETURN);
    vTaskStartScheduler();
    rs_reset(RS_CAN_RETURN);
}
