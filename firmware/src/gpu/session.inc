// USB and button dispatch. One pass services the console even if
// the panel is idle. Both the board and the session harness run this.
// Local key presses and error returns can also race a reply. The PLL
// change pauses interrupts. Defer returning to 240 MHz if the host has
// not yet acknowledged the last packet. Retry only from the idle menu.
static unsigned restore_at;
static bool restoring;
static bool clock_idle(void)
{
    return !usb_debug_connected() || usb_debug_raw_drain();
}
static void restore_clock(void)
{
    restoring=HZ!=240000000 && !clock_idle();
    if (restoring) restore_at=xTaskGetTickCount()+250;
    else clock_select(true);
}

#ifdef GPU_CLOCK_PROBE
#include "clock_probe.inc"
#endif

static void command(char *s)
{
    unsigned a[5];
#ifdef GPU_INDEX_TEST
    if (!active && !rx.staged && parameters(s,"index",1,a) && a[0]<=2) {
        index_policy=a[0];
        index_enabled=a[0]==1;
        answer("OK\n");
        return;
    }
    if (!strcmp(s,"index")) {
        snprintf(reply,sizeof reply,"IDX %u %u %u %u\n",index_enabled,index_short,index_packed,index_cycles);
        answer(reply);
        return;
    }
#endif
#ifdef GPU_CLOCK_PROBE
    if (!strcmp(s,"clockregs")) {
        snprintf(reply,sizeof reply,"REGS %u %u %08x\n",(unsigned)CRM->cfg_bit.apb1div,
                 (unsigned)CRM->cfg_bit.apb2div,(unsigned)EXMC_SNWTCFG0);
        answer(reply);
        return;
    }
    if (parameters(s,"clocktest",3,a)) {
        clock_probe(a[0],a[1],a[2]);
        return;
    }
#endif
    if (!active && !rx.staged && !fault && parameters(s,"snap",2,a) &&
        (a[0]==CUBE_CHECK || a[0]==ISLAND_CHECK || a[0]==RACE_CHECK) &&
        a[1]<(a[0]==RACE_CHECK?24u:8u) && !battery_is_critical()) {
        start(a[0],1,a[1],0,76800,true);
        if (!active) {answer("ERR\n");return;}
        snapshot=answer("RGB565 320 240\n");
        return;
    }
    if (!rx.staged && parameters(s,"pad",2,a) && a[1]<=3000 &&
        a[0]<KEY(BTN_POWER) && !(a[0]&1) && (!active || interactive)) {
        unsigned n=a[0],sec=a[1];
        unsigned pressed=n&~synthetic;
        if (!answer("OK\n") || !usb_debug_raw_drain()) { synthetic=0;return; }
        if (interactive) advance_to(xTaskGetTickCount()-1);
        synthetic=n;
        swallowed&=mask|synthetic;
        release_at=xTaskGetTickCount()+sec;
        if (pressed) keypress(pressed);
        return;
    }
#ifdef GPU_RALLY
    if (!strcmp(s,"city") && island_valid && !rx.staged) {
        city *v=world();
        snprintf(reply,sizeof reply,"CITY t=%u car=%d cash=%d jobs=%u heat=%d paused=%u map=%u job=%d x=%d z=%d hp=%d stars=%d weapon=%d ammo=%d shots=%u cop=%d\n",
                 v->ticks,v->driving,v->cash,v->jobs,v->heat,v->paused,v->map,v->clock,(int)v->x,(int)v->z,
                 v->health,v->stars,v->weapon,v->rounds[v->weapon],v->shots,v->deployed);
        answer(reply);
        return;
    }
#else
    if (!strcmp(s,"island") && island_valid && !rx.staged) {
        island *v=world();
        snprintf(reply,sizeof reply,"ISLAND t=%u gems=%u stock=%u done=%u paused=%u builder=%u\n",
                 v->ticks,v->found,v->blocks,v->done,v->paused,v->builder);
        answer(reply);
        return;
    }
#endif
#ifdef GPU_RALLY
    if (!strcmp(s,"physics")) {
        snprintf(reply,sizeof reply,"SOLVER ticks=%u avg_cycles=%u max_cycles=%u backlog=%u\n",
            solver_ticks,solver_ticks?(unsigned)(solver_cycles/solver_ticks):0,solver_peak,solver_backlog);
        answer(reply);return;
    }
    if (!strcmp(s,"rally")) {
        const vehicle_state *v=&game.car;
        snprintf(reply,sizeof reply,"RALLY kind=%u m=%d gear=%d rpm=%u speed=%d yaw=%d cam=%u notes=%u manual=%u abs=%u tc=%u dmg=%u penalty=%u gates=%u ms=%u jumps=%u drift=%u slip_deg=%d slide_ms=%u\n",
            game.kind,(int)game.cars->s,v->gear,(unsigned)v->rpm,(int)(v->u*100),(int)(v->rate*1000),
            game.camera,game.guide,game.manual,game.abs_on,game.tc && !game.drift,v->damage,game.penalty,
            game.gate,game.finish_ms,v->landings,game.drift,game.slip_degrees,game.slide_ticks*10);
        answer(reply);return;
    }
#endif
    if (!strcmp(s,"vehicle")) {
        snprintf(reply,sizeof reply,"CAR model=%u preview=%u finish=%u replay=%u angle=%u samples=%u\n",
                 game.model,game.showcase,game.finish_view,game.replay,game.angle,game.filmed);
        answer(reply);return;
    }
    if (!strcmp(s,"race")) {
        snprintf(reply,sizeof reply,"RACE mode=%u t=%u lap=%u pos=%u contacts=%u walls=%u passes=%u best=%u course=%u trial=%u ghost=%u detail=%u\n",
                 game.mode,game.elapsed,game.lap,game.position,game.contacts,game.wall_hits,game.passes,game.record,
                 game.course,game.trial,(unsigned)session_laps.best[game.course].at[MARKS-1],game.detail);
        answer(reply);
        return;
    }
    if (!active && !rx.staged && (!strcmp(s,"pll 192") || !strcmp(s,"pll 240"))) {
        if (!usb_debug_raw_drain()) {answer("ERR\n");return;}
        restoring=false;
        clock_select(s[4]=='2');
        answer("OK\n");
        show=true;
        return;
    }
    if (!strcmp(s,"usb")) {
        uint32_t rx_lost,stalls,heals;
        usb_debug_raw_counters(&rx_lost,&stalls,&heals);
        snprintf(reply,sizeof reply,"CDC recovered=%lu stalls=%lu heals=%lu\n",
                 (unsigned long)rx_lost,(unsigned long)stalls,(unsigned long)heals);
        answer(reply);
        return;
    }
    if (!strcmp(s,"input")) {
        snprintf(reply,sizeof reply,"PAD held=%u remote=%u frames=%u peak_ms=%u losses=%lu scans=%lu\n",
                 mask,synthetic,input_frames,peak_input_ms,
                 (unsigned long)key_losses,(unsigned long)key_scans);
        answer(reply);
        return;
    }
    if (!strcmp(s,"audio")) {
        snprintf(reply,sizeof reply,"AUDIO active=%u muted=%u samples=%u dry=%u clips=%u\n",
                 audible,muted,engine_samples(),engine_underruns(),engine_clips());
        answer(reply);
        return;
    }
    if (!strcmp(s,"stats2")) {
        snprintf(reply,sizeof reply,"GPU2 tris=%u live=%u retries=%u uploads=%u upload_us=%u over=%u late=%u min_fps=%u changes=%u worst_frame=%u metre=%u words=%u scene=%u\n",
                 run.scene_peak,run.active_peak,run.retries,run.uploads,run.upload_us,run.over_budget,run.late,run.min_fps,
                 run.budget.changes,run.worst_frame,run.worst_at,run.worst_row,run.worst_scene);
        answer(reply);
        return;
    }
    if (!active && parameters(s,"hist",1,a) && a[0]<512) {
        unsigned used=0;
        for (unsigned i=a[0];i<a[0]+32 && i<512;i++)
            used+=snprintf(reply+used,sizeof reply-used,"%u ",run.timing[i]);
        strcpy(reply+used,"\n");answer(reply);return;
    }
    if (!strcmp(s,"profile")) {
        snprintf(reply,sizeof reply,"GPUST1 words=%u peak=%u tris=%u scene_us=%u encode_us=%u "
                 "cast_us=%u packets=%u quality=%u changes=%u\n",
                 run.commands,run.peak,run.primitives,run.scene_us,run.encode_us,
                 run.cast_us,run.packets,run.budget.level,run.budget.changes);
        answer(reply);
        return;
    }
    if (!strcmp(s,"clock")) {
        snprintf(reply,sizeof reply,"SYS %lu tick %u cycles %lu scans %lu\n",
                 (unsigned long)system_core_clock,(unsigned)xTaskGetTickCount(),
                 (unsigned long)DWT->CYCCNT,(unsigned long)key_scans);
        answer(reply);
        return;
    }
    if (!active && HZ==240000000 && !strncmp(s,"fw ",3)) {
        update_command(s+3);
        // Upload storage aliases the voxel state even if the client cancels.
        if (rx.staged) island_valid=false;
        return;
    }
    if (rx.staged && strcmp(s,"?") && strcmp(s,"status")) { cancel_update(); answer("ERR\n"); return; }
    if (!strcmp(s,"?")) {
        snprintf(reply,sizeof reply,"GPU1 %uMHz cpu dma1 dma2 ram direct lines baseline compare cube serial racecheck race islandcheck island islandfast profile mesa race192 race120 trial pilot gpu2 gpu21 park replay"
#ifdef GPU_RALLY
                 " rally gpu22 city"
#endif
#ifdef GPU_INDEX_TEST
                 " idx"
#endif
                 "\n",US);
        answer(reply);
    }
    else if (!strcmp(s,"status")) status();
    else if (!strcmp(s,"stop")) {
        if (active) run.aborted=1;
        synthetic=0;
        show=true;
        answer("OK\n");
    } else if (!active && parameters(s,"times",1,a) && a[0]<run.frames && a[0]<SAMPLES) {
        unsigned n=a[0];
        unsigned first=run.frames>SAMPLES?run.frames-SAMPLES:0;
        size_t used=0;
        for (unsigned i=n;i<n+24 && i<run.frames-first;i++)
            used+=snprintf(reply+used,sizeof reply-used,"%u ",(unsigned)run.durations[(first+i)%SAMPLES]);
        strcpy(reply+used,"\n");
        answer(reply);
    } else if (!active && !fault && !rx.staged && parameters(s,"drive",1,a) &&
#ifdef GPU_RALLY
               a[0]<10 &&
#else
               a[0]<6 &&
#endif
               !mask && !synthetic && battery_read_mv()>=3500 && !battery_is_critical()) {
        // Exercise the real frame pipeline. A separate volatile lap bank
        // prevents synthetic laps from replacing the driver's records.
        static ghost_bank test_laps;
        #ifdef GPU_RALLY
        start(RACE,0,8*(a[0]>=6?0:a[0]>=4?2:a[0]&1),240,76800,true);
#else
        start(RACE,0,8*(a[0]>=4?2:a[0]&1),100,76800,true);
#endif
        if (active) {
            full_race=production=true;
            limit=16000;
#ifdef GPU_INDEX_TEST
            index_enabled=true;
#endif
            #ifdef GPU_RALLY
            memset(&test_laps,0,sizeof test_laps);
            game.ghosts=&test_laps;
            game.model=a[0]==2?1:a[0]==3 || a[0]==5?0:2;
            if(a[0]>=6) {game.kind=2;game.camera=a[0]-6;}
#else
            if (a[0]==2 || a[0]==3 || a[0]==5) {
                memset(&test_laps,0,sizeof test_laps);
                game.ghosts=&test_laps;
                race_tick(&game,0,TRIAL);
            }
#endif
            race_tick(&game,0,PAUSE);
        }
        answer(active?"OK\n":"ERR\n");
    } else if (!active && !fault && parameters(s,"pilot",1,a) && a[0]<2 &&
               !mask && !synthetic && battery_read_mv()>=3500 && !battery_is_critical()) {
        // One silent race from countdown to the first results frame.
        // At either clock this stays below the 4096-interval ring limit.
        start(RACE,HZ==240000000u,8*a[0],240,76800,true);
        limit=16000;
        if (active) {
            full_race=true;
#ifdef GPU_INDEX_TEST
            // The complete-race recorder keeps all 3 laps in 4096 slots.
            // Retain its original RGB565 timing at both benchmark clocks.
            index_enabled=false;
#endif
            race_tick(&game,0,PAUSE);
        }
        answer(active?"OK\n":"ERR\n");
    } else if (!active && !fault && parameters(s,"run",5,a)
                && a[0]<PATHS && a[1]<=4 && a[2]<(is_race(a[0])?24u:8u) && a[3]<=35 && a[4]
                && (a[4]==76800 || (!a[3] && a[0]<=DIRECT)) && !battery_is_critical()) {
        start(a[0],a[1],a[2],a[3],a[4],true);
        answer(active?"OK\n":"ERR\n");
    } else answer("ERR\n");
}

static void console(void)
{
    static gpu_line line;
    static uint32_t session;
    uint8_t buf[64];
    uint32_t next=usb_debug_raw_session();
    if (session!=next || !usb_debug_connected()) {
        session=next;
        line.used=0;
        synthetic=0;
        cancel_update();
        if (active && remote) run.aborted=1;
    }
    if (!usb_debug_connected()) return;
    unsigned n=usb_debug_raw_read(buf),now=xTaskGetTickCount();
    for (unsigned i=0;i<n;i++) {
        if (session!=usb_debug_raw_session()) break;
        switch (feed_line(&line,buf[i],now)) {
        case COMPLETE: command(line.text);break;
        case INVALID: cancel_update();answer("ERR\n");break;
        case MORE: break;
        }
    }
}

static unsigned selected=CPU,pattern=6,br=4;
// The launcher must still work if loading the FPGA failed.
static unsigned focus,game_rate=60;
static void launch(unsigned path)
{
    if (!clock_idle()) return;
    restoring=false;
    clock_select(game_rate!=48);
    start(path,game_rate==30,0,0,76800,false);
    if (!active) restore_clock();
}
static bool lab;

static void keypress(unsigned key)
{
    if (active) {
        if (full_race || (key&(KEY(BTN_MENU)|KEY(BTN_POWER)))) run.aborted=1;
        if (interactive) {
            action|=keys_to_game(key);
            #ifndef GPU_RALLY
            if ((key&KEY(BTN_SELECT)) && run.path==RACE)
                game.detail=last_detail=(game.detail+1)%3;
            #endif
            if (key&KEY(BTN_SAVE)) show_fps=!show_fps;
            if (key&KEY(BTN_PRM)) {
                #ifdef GPU_RALLY
                if (run.path==RACE && game.mode!=PAUSED) return;
                game.sound_off=!muted;
#endif
                muted=!muted;
                if (muted) quiet();
            }
        }
        return;
    }
    cancel_update();
    if (key&KEY(BTN_POWER)) power_off();
    if (key&KEY(BTN_MENU)) {lab=false;show=true;return;}
    if (!lab) {
        if (key&(KEY(BTN_LEFT)|KEY(BTN_RIGHT))) focus^=1;
        if (key&KEY(BTN_SELECT)) lab=true;
        if (key&KEY(BTN_PRM)) game_rate=game_rate==48?60:game_rate==60?30:48;
        show=true;
        if ((key&KEY(BTN_OK)) && !fault && !battery_is_critical())
            { launch(focus?ISLAND:RACE); return; }
        if (!(key&(KEY(BTN_CH1)|KEY(BTN_CH2)))) return;
    }
    if ((key&KEY(BTN_CH1)) && !fault && !battery_is_critical()) {
        launch(RACE);
        return;
    }
    if ((key&KEY(BTN_CH2)) && !fault && !battery_is_critical()) {
        launch(ISLAND);
        return;
    }
    if (key&KEY(BTN_LEFT)) selected=(selected+PATHS-1)%PATHS;
    if (key&KEY(BTN_RIGHT)) selected=(selected+1)%PATHS;
    if ((key&KEY(BTN_UP)) && br) br--;
    if ((key&KEY(BTN_DOWN)) && br<4) br++;
    if (key&KEY(BTN_MOVE)) pattern=(pattern+1)%8;
    show=true;
    if ((key&KEY(BTN_OK)) && !fault && !battery_is_critical())
        start(selected,br,pattern,5,76800,false);
}

// Called exactly once per real battery sample. This is an advance HUD
// warning only. The independent shutdown policy still uses raw ADC counts.
static bool low_power;
static void check_power(unsigned mv,unsigned low,bool charging)
{
    if (charging || mv>=3600) low_power=false;
    if (!charging && ((mv && mv<=3500) || low)) low_power=true;
    if (active && (battery_is_critical() || (full_race && low_power))) run.aborted=1;
}

static void session_step(unsigned now)
{
    if (rx.staged && now-last_update>5000) cancel_update();
    if (synthetic && (int32_t)(now-release_at)>=0) {
        if (interactive) advance_to(release_at-1);
        synthetic=0;
        swallowed&=mask;
    }
    console();
    if (!active) {
        if (restoring && (int32_t)(now-restore_at)>=0) restore_clock();
        if (show) menu();
        vTaskDelay(1);
        return;
    }
    if (remote && !usb_debug_connected()) run.aborted=1;
    bool changed=action || event_pending;
    // A snapshot represents the exact preset. Setup and USB latency
    // must not advance the pilot while the host waits for its first row.
    if (!run.aborted && !snapshot) play_tick();
    if (interactive && !run.aborted && !run.error) {
        bool racing=run.path==RACE;
        bool *warning=racing?&game.battery_warning:&world()->battery_warning;
        changed|=(*warning!=low_power);
        *warning=low_power;
        bool still=racing ? !game.replay && ((game.mode==READY && !game.showcase) || game.mode==PAUSED || (game.mode==FINISHED && !game.finish_view)) :
#ifdef GPU_RALLY
                            world()->paused || world()->map;
#else
                            world()->paused || world()->done;
#endif
        if (panel_idle(&static_frames,still,changed,racing?1:2)) {
            // Keep the scanner, power manager and console responsive.
            vTaskDelay(1);
            run.start=DWT->CYCCNT;
            return;
        }
        unsigned rate=show_fps && !still?fps.tenths:0;
        if (run.path==RACE) game.rate=rate;
        else world()->rate=rate;
    }
    if (!run.aborted && draw(words)) {
        unsigned end=DWT->CYCCNT,elapsed=end-run.start;
        run.durations[run.frames++%SAMPLES]=elapsed;
        unsigned bucket=elapsed/(US*100);
        if (bucket>511) bucket=511;
        if (run.timing[bucket]<65535) run.timing[bucket]++;
        run.over_budget+=elapsed>HZ/30;
        run.late+=elapsed>HZ/25;
        run.second_frames++;
        if (run.cycles%HZ+elapsed>=HZ) {
            if (!run.min_fps || run.second_frames<run.min_fps) run.min_fps=run.second_frames;
            run.second_frames=0;
        }
        run.cycles+=elapsed;
        if (interactive) finish_frame(&fps,elapsed/US);
        if (elapsed>run.worst) {
            run.worst=elapsed;
            run.worst_frame=run.frames;
            if (is_race(run.path)) {
                run.worst_at=(unsigned)game.cars[0].s%TRACK;
                run.worst_row=run.last_row;
                run.worst_scene=run.last_scene;
            }
        }
        if (event_pending && !action) {
            unsigned ms=xTaskGetTickCount()-pressed_at;
            if (ms>peak_input_ms) peak_input_ms=ms;
            input_frames++;
            event_pending=false;
        }
        if (run.path==RACE || scaled_race(run.path) || run.path==ISLAND || run.path==ISLAND_FAST)
            regulate(&run.budget,elapsed/US);
        run.start=end;
    }
    bool finished=full_race && game.mode==FINISHED;
    bool expired=run.frames>=limit || run.cycles>=(uint64_t)seconds*HZ;
    if (full_race && !finished && expired) run.aborted=1;
    if (run.error || run.aborted || finished || (!interactive && expired)) {
        if (production) { quiet();production=false; }
        if (interactive) {
            if (run.path==RACE) {
                last_course=game.course;
                memcpy(lap_record,game.records,sizeof lap_record);
                lap_record[last_course]=game.record;
            }
            quiet();
            interactive=false;
        }
        if (run.error) game_rate=30;
        snapshot=false;
        release_bus();
        if (run.error || run.aborted) restore_clock();
        active=full_race=false;
        if (!remote || run.aborted || run.error) show=true;
    }
}
