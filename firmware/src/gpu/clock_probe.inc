// Diagnostic build only. A single synchronous request, never a clock mode.
// IDs 60..72 select SPI MHz with core = APB1 = 2 * SPI. IDs 240..256
// select core MHz with APB1 = core / 2. Only the combinations below
// are accepted. SPI exceeds its rating in both groups. No flash write,
// button, normal command or reply is serviced until clocks are back.
static void clock_probe(unsigned rate,unsigned path,unsigned pattern)
{
    static const char *lock_reason;
    if (lock_reason) {
        answer(lock_reason);
        return;
    }
    unsigned n=0;
    switch (path) {
    case RAM_CHECK: case CUBE_CHECK: case RACE_CHECK: case ISLAND_CHECK: n=1;break;
    case DIRECT: case RACE: case RACE_120: case ISLAND_FAST: n=16;break;
    }
    crm_pll_mult_type multiplier;
    switch (rate) {
    case 60:  multiplier=CRM_PLL_MULT_30;break;
    case 62:  multiplier=CRM_PLL_MULT_31;break;
    case 64:  multiplier=CRM_PLL_MULT_32;break;
    case 68:  multiplier=CRM_PLL_MULT_34;break;
    case 72:  multiplier=CRM_PLL_MULT_36;break;
    case 240: multiplier=CRM_PLL_MULT_60;break;
    case 248: multiplier=CRM_PLL_MULT_62;break;
    case 256: multiplier=CRM_PLL_MULT_64;break;
    default: answer("ERR\n");return;
    }
    bool core=rate>=240;
    if ((EXMC_SNWTCFG0&0x300fffffu)!=LCD_EXMC_WRITE_TIMING ||
        !n || pattern>=8 ||
        active || restoring || rx.staged || fault || mask || synthetic || HZ!=240000000 ||
        battery_is_critical() || battery_read_mv()<3500 || !usb_debug_raw_drain()) {
        answer("ERR\n");
        return;
    }
    unsigned session=usb_debug_raw_session();
    unsigned hz=rate*(core?1000000u:2000000u);
    unsigned crc=probe_crc();
    clock_tree(hz,multiplier);
    if (probe_crc()!=crc) {
        clock_select(true);
        lock_reason="ERR CRC\n";
        answer(lock_reason);
        return;
    }
    start(path,0,pattern,0,76800,true);
    if (active) {
        if (HZ!=hz || CRM->cfg_bit.apb1div!=(core?CRM_APB1_DIV_2:CRM_APB1_DIV_1) ||
            CRM->cfg_bit.apb2div!=(hz>240000000?CRM_APB2_DIV_4:CRM_APB2_DIV_2) || (SPI3->ctrl1&0x78)!=0x40)
            run.error=31;
        unsigned since=xTaskGetTickCount();
        run.start=DWT->CYCCNT;
        while (!run.error && run.frames<n) {
            if (!usb_debug_connected() || session!=usb_debug_raw_session() ||
                xTaskGetTickCount()-since>900) {run.aborted=1;break;}
            if (n>1) play_tick();
            if (!draw(76800)) {if (!run.error) run.error=32;break;}
            unsigned end=DWT->CYCCNT,elapsed=end-run.start;
            run.durations[run.frames++]=elapsed;
            run.cycles+=elapsed;
            if (elapsed>run.worst) run.worst=elapsed;
            run.start=end;
        }
        release_bus();
    }
    if (!run.error && !run.aborted && probe_crc()!=crc) run.error=33;
    active=remote=false;
    clock_select(true);
    if (HZ!=240000000 || CRM->cfg_bit.apb1div!=CRM_APB1_DIV_2 ||
        CRM->cfg_bit.apb2div!=CRM_APB2_DIV_2 || (EXMC_SNWTCFG0&0x300fffffu)!=LCD_EXMC_WRITE_TIMING)
        NVIC_SystemReset();
    if (run.error) lock_reason="ERR hardware\n";
    else if (run.aborted || run.frames!=n) lock_reason="ERR interrupted\n";
    show=true;
    snprintf(reply,sizeof reply,"CLOCKTEST %u %u %u %u %u %u\n",rate,run.hz,run.frames,
             run.error,run.aborted,HZ);
    answer(reply);
}
