// Register model for the voluntary clock test. Every simulated write to
// a clock selector checks the *intermediate* CPU/peripheral frequencies.
#pragma once
typedef unsigned crm_pll_mult_type;
enum { CRM_PLL_MULT_30=30,CRM_PLL_MULT_31,CRM_PLL_MULT_32,
       CRM_PLL_MULT_34=34,CRM_PLL_MULT_36=36,CRM_PLL_MULT_48=48,CRM_PLL_MULT_60=60,CRM_PLL_MULT_62=62,CRM_PLL_MULT_64=64,
       CRM_CLOCK_SOURCE_PLL=2,CRM_SCLK_PLL=2,CRM_SCLK_HEXT=1,
       CRM_PLL_STABLE_FLAG=1,CRM_PLL_SOURCE_HEXT_DIV,CRM_PLL_OUTPUT_RANGE_GT72MHZ,
       CRM_APB1_DIV_1=0,CRM_APB1_DIV_2=4,CRM_APB2_DIV_2=4,CRM_APB2_DIV_4=5,RESET=0,SET=1,TRUE=1,FALSE=0 };
static struct {struct {unsigned apb1div,apb2div;} cfg_bit;} crm={{4,4}};
static struct {unsigned ctrl1,div,swevt,ists;} tmr3;
static struct {unsigned ctrl1;} spi={64};
static struct {unsigned CTRL,LOAD,VAL;} tick;
#define LCD_EXMC_WRITE_TIMING 0xa06u
static unsigned EXMC_SNWTCFG0=LCD_EXMC_WRITE_TIMING;
static bool corrupt;
static unsigned probe_crc(void) {return corrupt && HZ>240000000;}
#define CRM (&crm)
#define SPI3 (&spi)
#define TMR3 (&tmr3)
#define SysTick (&tick)
#define NVIC_SystemReset() abort()
#define __disable_irq() (interrupts=false)
#define __enable_irq() (interrupts=true)
#define __DSB() ((void)0)
#define __ISB() ((void)0)
#define crm_auto_step_mode_enable(x) ((void)0)
static unsigned source=2,pll=60,on=1,over;
static void check_tree(void)
{
    assert(!interrupts && !dma && !pending);
    unsigned mhz=source==1?8:pll*4;
    assert(mhz<=240 || mhz==248 || mhz==256);
    assert(mhz/(crm.cfg_bit.apb2div==4?2:4)<=120);
    if (source==2) {
        assert(crm.cfg_bit.apb2div==(mhz>240?5u:4u));
        assert(EXMC_SNWTCFG0==LCD_EXMC_WRITE_TIMING+(mhz>240?0x101u:0));
    }
    unsigned bus=crm.cfg_bit.apb1div==4?mhz/2:mhz;
    assert(bus<=128 || bus==136 || bus==144);
    if (source==2) assert(crm.cfg_bit.apb1div==(mhz<=144?0u:4u));
    if (bus>120) over++;
}
static void crm_sysclk_switch(unsigned v) {assert(v==1 || on);source=v;check_tree();}
static unsigned crm_sysclk_switch_status_get(void) {return source;}
static void crm_clock_source_enable(unsigned s,unsigned yes) {assert(s==2 && source==1);on=yes;}
static unsigned crm_flag_get(unsigned f) {assert(f==1);return on;}
static void crm_apb1_div_set(unsigned d) {assert(source==1);crm.cfg_bit.apb1div=d;check_tree();}
static void crm_apb2_div_set(unsigned d) {assert(source==1);crm.cfg_bit.apb2div=d;check_tree();}
static void crm_pll_config(unsigned s,unsigned m,unsigned range)
{assert(!on && s==CRM_PLL_SOURCE_HEXT_DIV && range==CRM_PLL_OUTPUT_RANGE_GT72MHZ);pll=m;}
static void system_core_clock_update(void) {system_core_clock=4000000*pll;}
static void buzzer_pwm_init(void)
{assert(interrupts && tick.LOAD==HZ/1000-1 && tmr3.div==HZ/20000-1);}
#include "clock.inc"
