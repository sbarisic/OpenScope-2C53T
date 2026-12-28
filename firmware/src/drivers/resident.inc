/* Shared by the two links. Header is sealed after objcopy. */
#include "resident.h"
#include "at32f403a_407.h"
#include "power.h"
#include "FreeRTOS.h"
#include "task.h"
#ifdef SDR_GUEST
#define SELF RS_RADIO,RS_ABI_3,RS_BASE_3
#else
#define SELF RS_SCOPE,RS_ABI_0,RS_BASE_0
#endif
__attribute__((section(".app_pair"),used))
const rs_header running_app={RS_MAGIC,0x2c53,2,SELF,0,0,__DATE__ " " __TIME__,{0},0,0,0};
static const uint8_t *rs_internal(unsigned id);
#include "resident_validate.h"
static const uint8_t *rs_internal(unsigned id) {return (const void*)bases[id];}
/* Shared retained words above both initial stacks, below DFU and boot counter. */
#define TOKEN ((volatile uint32_t *)RS_STACK)
/* Word 3 is the gap between the boot token and power request (+16).
 * Carry a session theme over validated application changes without writing
 * flash. A cold boot, watchdog or unknown token ignores retained RAM. */
#include "theme.h"
#define THEME_TAG 0x54484d00u
#define COOKIE 0x52423240u
static unsigned boot;
static bool software;
static bool session_theme;
bool rs_session_theme(void) {return session_theme;}
unsigned rs_request(void) {return boot;}
void rs_reset(unsigned request)
{
    __disable_irq();
    TOKEN[3]=THEME_TAG+theme_get_id();
    TOKEN[1]=~(COOKIE+request);
    TOKEN[0]=COOKIE+request;
    __DSB();
    NVIC_SystemReset();
}
void rs_dispatch(uint32_t cause)
{
#ifndef SDR_GUEST
    uint32_t word=TOKEN[0],inverse=TOKEN[1];
    TOKEN[0]=TOKEN[1]=0;
    software=(cause & (POWER_RSTF_SW|POWER_RSTF_POR|POWER_RSTF_WDT|POWER_RSTF_WWDT|POWER_RSTF_LP))==POWER_RSTF_SW;
    if(!software || word!=~inverse || word-COOKIE>RS_CAN_RETURN) return;
    boot=word-COOKIE;
    session_theme=TOKEN[3]-THEME_TAG<THEME_COUNT;
    if (TOKEN[3]-THEME_TAG<THEME_COUNT) theme_set((theme_id_t)(TOKEN[3]-THEME_TAG));
    if(boot!=RS_RADIO_BOOT && boot!=RS_TRIAL) return;
    if(!rs_valid(RS_SCOPE) || !rs_valid(RS_RADIO) || !rs_valid(RS_SDR)) {
        boot=RS_NORMAL; return;
    }
    const uint32_t *v=(const void*)RS_BASE_3;
    TOKEN[2]=boot;
    __disable_irq();
    SCB->VTOR=RS_BASE_3;
    __DSB(); __ISB();
    __asm__ volatile("msr msp,%0\n cpsie i\n bx %1"::"r"(v[0]),"r"(v[1]):"memory");
    __builtin_unreachable();
#else
    boot=TOKEN[2]; TOKEN[2]=0;
    if (TOKEN[3]-THEME_TAG<THEME_COUNT) theme_set((theme_id_t)(TOKEN[3]-THEME_TAG));
#endif
}
bool app_switch(void)
{
#ifdef SDR_GUEST
    if(!rs_valid(RS_SCOPE) || !rs_valid(RS_INSTRUMENT)) return false;
    vTaskDelay(pdMS_TO_TICKS(160));
    rs_reset(RS_NORMAL);
#else
    if(!rs_valid(RS_RADIO) || !rs_valid(RS_SDR)) return false;
    vTaskDelay(pdMS_TO_TICKS(160));
    rs_reset(RS_RADIO_BOOT);
#endif
    return false;
}
#ifdef SDR_GUEST
bool rs_can_write(void) {return false;}
#else
#include "resident_update.inc"
#endif
