// Two independent command packets. DMA owns the current one and the CPU
// fills the next one. Return the previous RGB565 row directly to the LCD.
static unsigned next_row,next_slot,encode_cycles;
static void prepare_next(void)
{
    struct graphics *g=&storage.gfx;
    unsigned tick=DWT->CYCCNT;
    encode_line(&g->scene,&g->lines[next_slot],next_row);
#ifdef GPU_INDEX_TEST
    next_tagged=index_enabled && next_row<HEIGHT &&
                index_build(&g->lines[next_slot],&palettes[next_palette]);
#endif
    // A v1 half-bright row can overwrite the high half of a palette.
#ifdef GPU_INDEX_TEST
    if (next_tagged && g->scene.materials)
        for (unsigned i=0;i<g->lines[next_slot].used;i+=4)
            if ((g->lines[next_slot].data[i]&0xfc00)==0x7000) {
                memcpy(palettes[next_palette].rgb+128,g->scene.materials+1024,256);
                break;
            }
#endif
    encode_cycles+=DWT->CYCCNT-tick;
    pending_line=false;
}

// Immutable packs may be reused only after a fully acknowledged frame.
// Drop the binding on entry so every error forces a complete re-upload.
static const uint16_t *resident_pack,*resident_verge;
static bool present(void)
{
    struct graphics *g=&storage.gfx;
    unsigned tick=DWT->CYCCNT;
    encode_cycles=cast_cycles=0;
    unsigned path=run.path;
    if (path==RACE && game.detail)
        path=game.detail==1?RACE_192:RACE_120;
    bool race_scale=scaled_race(path);
    bool compact=run.path==ISLAND_FAST || race_scale;
    bool land=run.path==ISLAND || run.path==ISLAND_FAST;
    if (run.path==RACE || race_scale) game.quality=run.budget.level;
    if (land) world()->quality=run.budget.level;
    if (is_race(run.path))
        race_scene(&g->scene,&game,run.frames);
#ifdef GPU_RALLY
    else if (land || run.path==ISLAND_CHECK) city_scene(&g->scene,world());
#else
    else if (land && run.frames && world()->draw) voxel_prepare(&g->scene,world(),true);
    else if (land || run.path==ISLAND_CHECK) voxel_scene(&g->scene,world());
#endif
    else demo(&g->scene,run.frames+(run.path==CUBE_CHECK?29*run.pattern:0));
    run.scene_us+=(DWT->CYCCNT-tick)/US;
    bool compare=run.path==CUBE_CHECK || run.path==RACE_CHECK || run.path==ISLAND_CHECK;
    unsigned previous=0;
    unsigned uploads=upload_count(&g->scene);
    unsigned first_chunk=0;
    if (!compare && run.frames && resident_pack && resident_pack==g->scene.materials) {
        uploads=resident_verge==g->scene.verge?0:4;
        first_chunk=12;
    }
    resident_pack=NULL;
    if (uploads) {
        unsigned begin=DWT->CYCCNT;
        run.uploads+=uploads;
        for (unsigned i=0;i<uploads;i++) {
            packet *p=g->lines;
            texture_packet(&g->scene,p,first_chunk+i);
            uint16_t cmd[]={0x4704,254-uploads+i,0,p->check},reply[4];
            GPIOB->clr=CS;
            if (!spi_words(cmd,reply,4,false)) return false;
            if (reply[1]!=0x4751 || (i && reply[2]!=previous) || reply[3]!=(0x9800|cmd[1])) return fail(25);
            previous=0x800|cmd[1];
            if (!spi_words(p->data,g->actual,320,false)) return false;
            GPIOB->scr=CS;
            if (compare && !reference(p,g->ref,g->tex)) return fail(21);
        }
        run.upload_us+=(DWT->CYCCNT-begin)/US;
    }
    if (!compare) lcd_set_window(0,0,320,240);
#ifdef GPU_INDEX_TEST
    bool read_tags=false;
    bool pipeline=index_enabled && !compare;
    next_palette=0;
#endif
    next_row=next_slot=0;
    prepare_next();
    bool draining=false;
    unsigned submitted=0,repeat=0;
    for (unsigned y=0;y<=240;) {
        // The bank selector follows submitted packets, not screen parity.
        unsigned slot=submitted&1;
        packet *p=&g->lines[slot];
        uint16_t cmd[]={0x4704,((run.frames&7)<<8)|submitted,0,p->check},reply[4];
#ifdef GPU_INDEX_TEST
        unsigned prior_palette=next_palette?next_palette-1:2;
        if (++next_palette==3) next_palette=0;
        bool expand=read_tags;
        bool half=expand && index_fits(p);
        if (expand) {
            cmd[0]=half?0x4705:0x4706;
            if (half) cmd[3]=index_crc(p->check);
            index_short+=half;
            index_packed++;
        }
        read_tags=next_tagged;
        cmd[2]=read_tags?0x8000:0;
        unsigned words_out=half?160:320;
        bool buffered=(compact || g->scene.composite) && !pipeline && !compare;
#else
        unsigned words_out=320;
        bool buffered=(compact || g->scene.composite) && !compare;
#endif
        submitted++;
        GPIOB->clr=CS;
        if (!spi_words(cmd,reply,4,false)) return false;
        if (reply[1]!=0x4751 || (previous && reply[2]!=previous) || reply[3]!=(0x9800|cmd[1])) {
            run.mismatch=(y<<16)|reply[2];
            return fail(20);
        }
        previous=0x800|cmd[1];
        unsigned copies=race_scale?race_rows(path,game.mode,y):
#ifdef GPU_RALLY
                        run.path==ISLAND_FAST?2:
#else
                        compact?voxel_rows(world(),y):
#endif
                        1;
        next_row=y+copies;
        next_slot=slot^1;
        pending_line=y<240 && !compare && run.path!=SERIALIZED;
        volatile uint16_t *dst=compare || !y?g->actual:buffered?g->repeat[slot]:LCD_DATA_ADDR;
#ifdef GPU_INDEX_TEST
        if (pipeline) dst=index_input(slot);
#endif
        if (!spi_words(p->data,dst,words_out,false)) {
            pending_line=false;
            return false;
        }
        GPIOB->scr=CS;
#ifdef GPU_INDEX_TEST
        if (pipeline && y) {
            queued.copies=repeat;
            queued.slot=slot;queued.source=y-repeat;
            queued.palette=expand?&palettes[prior_palette]:NULL;
        } else if (expand) {
            unsigned before=DWT->CYCCNT;
            index_expand(g->repeat[slot],g->actual,&palettes[prior_palette]);
            index_cycles+=DWT->CYCCNT-before;
            if (compare) memcpy(g->actual,g->repeat[slot],sizeof g->actual);
        }
#endif
        if (buffered && y) {
            uint16_t *line=g->repeat[slot];
#ifdef GPU_RALLY
            if (run.path==ISLAND_FAST) city_pair(&g->scene,line,y-repeat);
            else
#endif
            {
                if (g->scene.composite) g->scene.composite(&g->scene,line,y-repeat);
                if (repeat==2) memcpy(line+320,line,640);
            }
            if (draining && !panel_finish(PANEL)) return false;
            panel_start_dma(PANEL,line,320*repeat);
            draining=true;
        }
        repeat=copies;
        if (compare && y) {
            if (!reference(&g->lines[(y-1)&1],g->ref,g->tex)) return fail(21);
            for (unsigned i=0;i<320;i++) if (g->ref[i]!=g->actual[i]) {
                run.mismatch=(y-1)*320+i;
                run.checksum=((unsigned)g->ref[i]<<16)|g->actual[i];
                return fail(22);
            }
            if (snapshot) {
                // Add a sequence word to keep every row short-packet terminated.
                if (g->scene.composite) g->scene.composite(&g->scene,g->actual,y-1);
                uint16_t row[321];
                row[0]=y-1;
                memcpy(row+1,g->actual,sizeof g->actual);
                if (!usb_debug_raw_write((const uint8_t *)row,sizeof row)) return fail(24);
                watchdog_feed();
            }
        }
        if (y<240 && (pending_line || compare || run.path==SERIALIZED)) prepare_next();
        y+=copies;
    }
#ifdef GPU_INDEX_TEST
    if (pipeline) {
        if (!index_submit() || (queued.draining && !panel_finish(PANEL))) return false;
        queued.draining=false;
    }
#endif
    if (draining && !panel_finish(PANEL)) return false;
#ifndef GPU_RALLY
    if (land) while (world()->next_column<VIEW_W) profile_column();
#endif
    run.packets+=submitted+uploads;
    resident_pack=g->scene.skipped?NULL:g->scene.materials;
    resident_verge=g->scene.verge;
    if (g->scene.active_peak>run.active_peak) run.active_peak=g->scene.active_peak;
    if (g->scene.num>run.scene_peak) run.scene_peak=g->scene.num;
    run.retries+=g->scene.retries;
    run.primitives+=g->scene.num;
    run.commands+=g->scene.commands;
    run.last_row=g->scene.peak;run.last_scene=g->scene.num;
    if (g->scene.peak>run.peak) run.peak=g->scene.peak;
    run.encode_us+=encode_cycles/US;
    run.cast_us+=cast_cycles/US;
    run.stalls+=g->scene.skipped;
    return !g->scene.skipped || fail(23);
}
