// Fixed-step simulation and scene initialization shared with the host
// session harness. Hardware callbacks are supplied by the platform.
static unsigned fault,limit,seconds,words,mask;
static bool active,remote,full_race,island_valid,launcher_visible,show=true;
race game;
static ghost_bank session_laps;
static unsigned action,physics_at,lap_record[COURSES],last_course,last_detail;
static unsigned pressed_at,peak_input_ms,input_frames;
static bool event_pending,show_fps;
static frame_rate fps;
static unsigned static_frames;
static bool interactive,muted,audible,production;
static enum cue sound;
static void quiet(void)
{
    buzzer_pwm_off();
    audible=false;
}
static unsigned synthetic,release_at;
bool snapshot;
static void keypress(unsigned key);
static unsigned keys_to_game(unsigned held)
{
    return ((held&KEY(BTN_UP))?GO:0)|((held&KEY(BTN_DOWN))?BRAKE:0)|
        ((held&KEY(BTN_LEFT))?LEFT:0)|((held&KEY(BTN_RIGHT))?RIGHT:0)|
        ((held&KEY(BTN_OK))?PAUSE:0)|((held&KEY(BTN_AUTO))?RESET_CAR:0)|
        ((held&KEY(BTN_CH1))?STRAFE_L:0)|((held&KEY(BTN_CH2))?STRAFE_R:0)|
        #ifdef GPU_RALLY
        ((held&KEY(BTN_PRM)) && run.path==RACE?HANDBRAKE:0)|
        ((held&KEY(BTN_MOVE)) && run.path==RACE?CAM:0)|
        ((held&KEY(BTN_SELECT)) && run.path==RACE?NOTES:0)|
#endif
        ((held&KEY(BTN_MOVE))?DIG:0)|((held&KEY(BTN_SELECT))?PLACE:0)|
        ((held&KEY(BTN_TRIGGER))?NEW_ISLAND:0);
}
// Account for every completed simulation interval before applying a
// queued input edge. The ISR time, not the next frame boundary, determines
// the first tick affected by the new state. Signed subtraction handles
// tick wrap and ignores stale events from just before launching a game.
static unsigned swallowed;
#ifdef GPU_RALLY
static unsigned solver_peak,solver_ticks,solver_backlog;
static uint64_t solver_cycles;
#endif
static void advance_to(unsigned now)
{
    bool land=run.path==ISLAND || run.path==ISLAND_FAST || run.path==ISLAND_CHECK;
    if (!land && !is_race(run.path)) return;
#ifdef GPU_RALLY
    int due=(int32_t)(now-physics_at)/10;
    if(!land && due>(int)solver_backlog) solver_backlog=due;
#endif
    while ((int32_t)(now-physics_at)>=10) {
        physics_at+=10;
        if (synthetic && (int32_t)(physics_at-release_at)>=0) {synthetic=0;swallowed&=mask;}
        unsigned held=keys_to_game((mask|synthetic)&~swallowed)|action;
        if (land) {
#ifdef GPU_RALLY
            if(interactive)city_tick(world(),held,action);
            else city_demo(world());
#else
            island *v=world();
            unsigned before=v->found,stock=v->blocks;
            float vy=v->vy;
            voxel_tick(v,interactive?held:voxel_pilot(v),
                       interactive?action:(!v->done && v->ticks%72==0?PAUSE:0));
            if (interactive && !muted) {
                if (!v->ticks || v->paused) sound=NONE;
                else if (v->found>before) sound=v->done?COMPLETE_ISLE:BEACON;
                else if (sound<BEACON && v->blocks!=stock) sound=v->blocks>stock?CHISEL:BUILD;
                else if (sound==NONE && v->vy>0 && vy<=0) sound=HOP;
            }
#endif
        } else {
            unsigned controls=interactive?held:race_pilot(&game);
#ifdef GPU_RALLY
            unsigned begin=DWT->CYCCNT;
#endif
            race_tick(&game,controls,action);
#ifdef GPU_RALLY
            if(game.mode==RACING && !game.replay) {
                unsigned dt=DWT->CYCCNT-begin;
                solver_ticks++;solver_cycles+=dt;
                if(dt>solver_peak)solver_peak=dt;
            }
#endif
        }
        action=0;
    }
}

static void physical_event(key_event_t e)
{
    if (interactive) advance_to(e.ms-1);
    unsigned pressed=e.held&~mask;
    mask=e.held;
    swallowed&=mask|synthetic;
    if (!pressed) return;
    if (interactive && !event_pending) {
        event_pending=true;
        pressed_at=e.ms;
    }
    keypress(pressed);
}

static void play_tick(void)
{
    advance_to(xTaskGetTickCount());
    if (interactive && run.path==ISLAND_FAST) {
#ifdef GPU_RALLY
        city *v=world();
        bool fire=v->gunshot;
        v->gunshot=false;
        if(!muted && !v->paused && !v->map && !v->driving){
            if(audible && (sound!=SHOT || engine_finished() || fire))quiet();
            sound=SHOT;
            if(fire){engine_cue(SHOT);arcade_pwm_start();audible=true;}
        }else if(!muted && v->driving && !v->paused && !v->map){
            if(sound==SHOT && audible)quiet();
            sound=NONE;
            if(!audible)engine_reset();
            engine_fill(&v->motor);
            if(!audible){arcade_pwm_start();audible=true;}
        }else if(audible)quiet();
#else
        if (audible && (world()->paused || !world()->ticks || engine_finished())) quiet();
        if (sound!=NONE && !muted) {
            if (audible) quiet();
            engine_cue(sound);
            arcade_pwm_start();
            audible=true;
        }
        sound=NONE;
#endif
        return;
    }
    if (run.path!=RACE && run.path!=RACE_CHECK) return;
    if ((interactive || production) && !muted && !game.replay && (game.mode==RACING || game.mode==COUNTDOWN)) {
        if (!audible) engine_reset();
        engine_fill(&game);
        if (!audible) {arcade_pwm_start();audible=true;}
    } else if (audible) quiet();
}
static char reply[384];

static bool answer(const char *s)
{
    // A transfer ending on a USB full-speed packet boundary can remain
    // pending on Windows CDC until a subsequent short packet arrives.
    size_t n=strlen(s);
    bool ok=true;
    if (n && !(n%64)) {
        ok=usb_debug_raw_write((const uint8_t *)s,n-1);
        s+=n-1;n=1;
    }
    if (ok) ok=usb_debug_raw_write((const uint8_t *)s,n);
    if (!ok && active && remote)
        run.aborted=1;
    return ok;
}

static void status(void)
{
    snprintf(reply,sizeof reply,
        "GPU1 fault=%u busy=%u path=%s br=%u pat=%u frames=%u err=%u abort=%u "
        "cycles=%lu:%lu work=%u sum=%u stalls=%u setup=%u worst=%u bad=%u stack=%u mv=%u keys=%u hz=%u\n",
        fault,active,paths[run.path],run.br,run.pattern,run.frames,run.error,run.aborted,
        (unsigned long)(run.cycles>>32),(unsigned long)(run.cycles&0xffffffff),
        run.work,run.checksum,run.stalls,run.setup,run.worst,run.mismatch,
        (unsigned)uxTaskGetStackHighWaterMark(NULL),battery_read_mv(),mask,run.hz);
    answer(reply);
}

static void cancel_update(void);
#ifdef GPU_INDEX_TEST
// Explicit overrides are for USB A/B runs only.
static unsigned index_policy=2;
#endif
static void start(unsigned path,unsigned br,unsigned pat,unsigned sec,unsigned n,bool usb)
{
    cancel_update();
    launcher_visible=false;
    full_race=production=false;
#ifdef GPU_RALLY
    solver_cycles=solver_ticks=solver_peak=solver_backlog=0;
#endif
    memset(&run,0,sizeof run);
    run.hz=HZ;
    run.budget.level=2;
    sound=NONE;
    event_pending=false;
    peak_input_ms=input_frames=0;
    fps=(frame_rate){0};
    static_frames=0;
    run.path=path;
#ifdef GPU_INDEX_TEST
    bool indexed=is_race(path);
#ifdef GPU_RALLY
    indexed|=path==ISLAND || path==ISLAND_FAST;
#endif
    index_enabled=usb && index_policy<2 ? index_policy!=0 : indexed;
#endif
    run.br=br;
    run.pattern=pat;
    interactive=(path==RACE || path==ISLAND) && !usb;
    // The compact path repeats only identical rows. Leave the direct
    // path selectable through USB for paired measurement runs.
    if (interactive && path==ISLAND) run.path=ISLAND_FAST;
    // Do not pass a held launcher shortcut through to the game.
    swallowed=(mask|synthetic)&(KEY(BTN_CH1)|KEY(BTN_CH2));
    island_valid=path==ISLAND || path==ISLAND_FAST || path==ISLAND_CHECK;
    if (island_valid) {
        action=0;
#ifdef GPU_RALLY
        city_begin(world());
        if (usb) city_preset(world(),pat);
#else
        voxel_begin(world(),1);
        if (usb) island_preset(world(),pat);
#endif
        physics_at=xTaskGetTickCount();
    }
    if (is_race(path)) {
        race_init(&game);
        if (interactive) {
            game.ghosts=&session_laps;
#ifdef GPU_RALLY
            game.sound_off=muted;
#endif
            game.course=last_course;
            game.detail=last_detail;
            game.record=lap_record[last_course];
            memcpy(game.records,lap_record,sizeof lap_record);
        } else if (usb) race_preset(&game,pat);
        action=0;
        physics_at=xTaskGetTickCount();
    }
    seconds=sec;
    words=n;
    limit=sec?SAMPLES:1;
    remote=usb;
    show=false;
    active=begin_bus();
    if (!active) {
        interactive=false;
        show=true;
        return;
    }
    run.start=DWT->CYCCNT;
}
