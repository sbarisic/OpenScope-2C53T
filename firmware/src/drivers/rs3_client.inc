#include "rs3_boot.h"
#include "rs3_validate.h"
#include "rs3_services.h"
#include "theme.h"
#include "FreeRTOS.h"
#include "task.h"
#include "button_scan.h"
#if defined(RS3_RADIO)
#define SELF RS_RADIO,RS_ABI_3,RS_BASE_3
#elif defined(RS3_CAN)
#define SELF RS_CAN_APP,RS_ABI_6,RS_BASE_6
#else
#define SELF RS_SCOPE,RS_ABI_0,RS_BASE_0
#endif
__attribute__((section(".app_pair"),used))
const rs_header running_app={.magic=RS_MAGIC,.board=0x2c53,.layout=3,.id=SELF};
static bool session_theme;
unsigned rs_request(void) {return RS3_STATE->request;}
bool rs_session_theme(void) {return session_theme;}
bool rs_testing(void) {return RS3_STATE->trial!=0;}
bool rs_can_write(void) {return false;}
void rs_prepare(void) {}
void rs_dispatch(uint32_t cause)
{
    (void)cause;
    rs_bind();
    theme_init(THEME_DARK_BLUE);
    unsigned value=RS3_TOKEN[3]-0x54484d00;
    if(value<THEME_COUNT) {
        session_theme=true;
        theme_set((theme_id_t)value);
    }
    rs3_battery_restore();
}
void rs_reset(unsigned request)
{
    __disable_irq();
    if(request==RS_PASSED && rs_testing())
        RS3_STATE->answer=RS3_STATE->challenge;
    rs3_battery_save();
    RS3_TOKEN[3]=0x54484d00u+theme_get_id();
    RS3_TOKEN[2]=~fwl_crc32_update(~0u,(const void *)RS3_STATE,sizeof *RS3_STATE) ^ request;
    RS3_TOKEN[1]=~(RS3_COOKIE+request);
    RS3_TOKEN[0]=RS3_COOKIE+request;
    __DSB();
    NVIC_SystemReset();
}
void rs_health(bool ready)
{
    if(!rs_testing()) return;
    if(ready && key_scans>30) rs_reset(RS_PASSED);
    if(xTaskGetTickCount()>pdMS_TO_TICKS(2400)) rs_reset(RS_NORMAL);
}
bool app_switch(void)
{
#ifdef SDR_GUEST
    if(!rs_valid(RS_SCOPE)||!rs_valid(RS_INSTRUMENT)) return false;
    vTaskDelay(pdMS_TO_TICKS(160));
    rs_reset(RS_NORMAL);
#else
    if(!rs_valid(RS_RADIO)||!rs_valid(RS_SDR)) return false;
    vTaskDelay(pdMS_TO_TICKS(160));
    rs_reset(RS_RADIO_BOOT);
#endif
    return false;
}
