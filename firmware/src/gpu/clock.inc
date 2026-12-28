// Volatile experiment. Switch only with SPI and both DMA engines idle.
// HEXT remains enabled, USB keeps its ACC-trimmed HICK clock.
// The standard application always uses APB1/2 and APB2/2.
#ifdef GPU_CLOCK_PROBE
static void clock_tree(unsigned desired,crm_pll_mult_type multiplier)
{
#else
static void clock_select(bool normal)
{
    unsigned desired=normal?240000000:192000000;
#endif
    if (system_core_clock==desired) return;
    watchdog_feed();
    buzzer_pwm_off();
    __disable_irq();
    SysTick->CTRL=0;
    TMR3->ctrl1=0;
    crm_auto_step_mode_enable(TRUE);
    crm_sysclk_switch(CRM_SCLK_HEXT);
    unsigned limit=80000;
    while (crm_sysclk_switch_status_get()!=CRM_SCLK_HEXT && --limit) {}
    if (!limit) NVIC_SystemReset();
    crm_clock_source_enable(CRM_CLOCK_SOURCE_PLL,FALSE);
    limit=80000;
    while (crm_flag_get(CRM_PLL_STABLE_FLAG)!=RESET && --limit) {}
    if (!limit) NVIC_SystemReset();
#ifdef GPU_CLOCK_PROBE
    // Change the divisor only while on the slow external crystal. In
    // particular, restore /2 BEFORE bringing the 240 MHz PLL back online.
    bool fast=desired<=144000000;
    crm_apb1_div_set(fast?CRM_APB1_DIV_1:CRM_APB1_DIV_2);
    bool oc=desired>240000000;
    crm_apb2_div_set(oc?CRM_APB2_DIV_4:CRM_APB2_DIV_2);
    // Give both LCD write phases an extra HCLK above rated speed.
    EXMC_SNWTCFG0=LCD_EXMC_WRITE_TIMING+(oc?0x101u:0);
    if (CRM->cfg_bit.apb1div!=(fast?CRM_APB1_DIV_1:CRM_APB1_DIV_2) ||
        CRM->cfg_bit.apb2div!=(oc?CRM_APB2_DIV_4:CRM_APB2_DIV_2) ||
        (EXMC_SNWTCFG0&0x300fffffu)!=LCD_EXMC_WRITE_TIMING+(oc?0x101u:0)) NVIC_SystemReset();
#else
    crm_pll_mult_type multiplier=normal?CRM_PLL_MULT_60:CRM_PLL_MULT_48;
#endif
    crm_pll_config(CRM_PLL_SOURCE_HEXT_DIV,multiplier,CRM_PLL_OUTPUT_RANGE_GT72MHZ);
    crm_clock_source_enable(CRM_CLOCK_SOURCE_PLL,TRUE);
    limit=80000;
    while (crm_flag_get(CRM_PLL_STABLE_FLAG)!=SET && --limit) {}
    if (!limit) NVIC_SystemReset();
    crm_sysclk_switch(CRM_SCLK_PLL);
    limit=80000;
    while (crm_sysclk_switch_status_get()!=CRM_SCLK_PLL && --limit) {}
    if (!limit) NVIC_SystemReset();
    crm_auto_step_mode_enable(FALSE);
    system_core_clock_update();
    if (system_core_clock!=desired) NVIC_SystemReset();
    TMR3->div=desired/20000-1;
    TMR3->swevt=1;
    TMR3->ists=0;
    TMR3->ctrl1=1;
    SysTick->LOAD=desired/1000-1;
    SysTick->VAL=0;
    SysTick->CTRL=7;
    __DSB();
    __ISB();
    __enable_irq();
    buzzer_pwm_init();
}

#ifdef GPU_CLOCK_PROBE
static void clock_select(bool normal)
{
    clock_tree(normal?240000000:192000000,normal?CRM_PLL_MULT_60:CRM_PLL_MULT_48);
}
#endif
