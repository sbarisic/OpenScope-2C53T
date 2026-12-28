/* OSC2 page access shared by the resident apps. */
static bool program_menu(unsigned i,unsigned id,uint32_t v)
{
    uint32_t w[]={MENU_V1+id,v,menu_check(id,v)};
    for (unsigned j=0;j<3;j++)
        if (flash_word_program(STARTUP_SETTINGS_ADDR+4*(i+j),w[j])!=FLASH_OPERATE_DONE ||
            startup_page[i+j]!=w[j]) return false;
    return true;
}
#ifdef RESIDENT
static unsigned scan_menu_page(uint32_t *out,bool *guard)
{
    if (!startup_record_valid() || !profile_writable(startup_page,6)) return 0;
    return pref_decode_page(out,guard,startup_page,STARTUP_PAGE_WORDS,NULL,NULL,NULL);
}

uint32_t menu_pref_read(unsigned id)
{
    uint32_t out[PREF_COUNT];
    memset(out,255,sizeof out);
    return id<PREF_COUNT && scan_menu_page(out,NULL) ? out[id]:UINT32_MAX;
}

bool menu_pref_save(unsigned id,uint32_t value)
{
    if (!menu_valid(id,value)) return false;
#ifndef SDR_GUEST
    if (guard_config_fault || limits_changed() ||
        memcmp(&saved_audio,&audio_config,sizeof saved_audio)) return false;
#endif
    vTaskSuspendAll();
    uint32_t out[PREF_COUNT];
    memset(out,255,sizeof out);
    bool armed=false;
    unsigned i=scan_menu_page(out,&armed);
    bool ok=i && out[id]==value;
#ifdef SDR_GUEST
    /* First save on an unused device. Only initialize a completely blank
     * page. Radio never erases, repairs or compacts instrument settings. */
    if (!i) {
        unsigned j=0;
        while (j<STARTUP_PAGE_WORDS && startup_page[j]==UINT32_MAX) ++j;
        if (j==STARTUP_PAGE_WORDS) {
            uint32_t w[]={STARTUP_SETTINGS_MAGIC,STARTUP_SETTINGS_VERSION,
                          STARTUP_MODE_DEFAULT,startup_settings_checksum(STARTUP_MODE_DEFAULT)};
            flash_bank2_unlock();
            for (j=0;j<4;j++)
                if (flash_word_program(STARTUP_SETTINGS_ADDR+4*j,w[j])!=FLASH_OPERATE_DONE ||
                    startup_page[j]!=w[j]) break;
            flash_bank2_lock();
            if (j==4) i=scan_menu_page(out,&armed);
        }
    }
#else
    /* A deliberate OpenScope save can also free a full page for Radio. */
    if ((!i || i+3>STARTUP_PAGE_WORDS) && !armed) {
        ok=false;
        if (startup_mode_save(startup_mode)) {
            i=scan_menu_page(out,&armed);
            ok=i && out[id]==value;
        }
    }
#endif
    if (!ok && i && i+3+(armed?PREF_WORDS:0)<=STARTUP_PAGE_WORDS) {
        flash_bank2_unlock();
        ok=program_menu(i,id,value);
        flash_bank2_lock();
    }
    (void)xTaskResumeAll();
    return ok;
}
#endif
