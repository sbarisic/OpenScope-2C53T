/* Store simulation commands, never CPU stack contents or addresses. Replaying
 * without drawing gives the engine ownership of all object relationships.
 * Snapshot compatibility is tied to this input format and the prepared WAD. */
#include "platform.h"
#include "audio_mix.h"
#include "gpu.h"
#include "store.h"
#include <string.h>
#include "doomdef.h"
#include "doomstat.h"
#include "global_data.h"
#include "g_game.h"
#include "d_main.h"
#include <stdio.h>
#include "s_sound.h"
#include "st_stuff.h"
#include "pwm_audio.h"
#include "watchdog.h"
#include "lcd.h"

typedef struct {
    uint16_t count;
    int16_t turn;
    int8_t forward, side;
    uint8_t buttons, paused;
} run_t;
typedef struct {
    uint32_t version, skill, first_tick, first_base, duration, digest, map, turn;
} checkpoint_t;
_Static_assert(sizeof(checkpoint_t)==32 && sizeof(run_t)==8,"log layout");
static checkpoint_t state;
static run_t run;
static bool playing, restoring, dirty, failed;
static unsigned action;
uint8_t game_move_phase;

#ifdef DOOM_GPU
__attribute__((section(".text.fast.double"),optimize("O3")))
#endif
void game_double(uint8_t *p) {
    if(!low_detail) return;
    // The aligned, little-endian framebuffer contains two pairs per word.
    for(unsigned x=0;x<320*168;x+=4) {
        uint32_t word;
        memcpy(&word,p+x,4);
        word &= 0x00ff00ffu;
        word |= word<<8;
        memcpy(p+x,&word,4);
    }
}

void game_prefs(bool load) {
    uint8_t v[6]={_g->alwaysRun,_g->gamma,_g->showMessages,_g->snd_SfxVolume,
                  _g->snd_MusicVolume,low_detail};
    if(load) {
        if(!game_load_record(1,v,sizeof v)||v[3]>15||v[4]>15||v[1]>=5) return;
        _g->alwaysRun=!!v[0]; _g->gamma=v[1]; _g->showMessages=!!v[2];
        _g->snd_SfxVolume=v[3]; _g->snd_MusicVolume=v[4]; low_detail=!!v[5];
        S_SetSfxVolume(v[3]); S_SetMusicVolume(v[4]);
    } else if(!game_save_record(1,v,sizeof v)) game_fail("Preferences write failed");
}

/* A short local benchmark can only start from the idle title. It uses
 * normal G_Ticker simulation, bypasses the save log, and restores detail.
 * Exclude the level load and wipe from the frame interval histogram. */
static struct {
    uint32_t start, last, late, elapsed, delays;
    uint16_t hist[513], count, tics, last_tic, first_tic;
    unsigned music, sfx, max_ms, max_samples, lost, route;
    mix_stats_t mix;
    bool active, detail, previous;
} bench;

mix_stats_t *game_mix_stats(void) {
    return bench.active && bench.first_tic ? &bench.mix : NULL;
}

void game_mix_report(char *msg, unsigned len) {
    const mix_stats_t *m = &bench.mix;
    snprintf(msg,len,"gain=15 music_gain=18 refills=%lu ticks=%lu first=%lu full=%lu late_blocks=%lu "
             "samples=%lu peak=%lu abs_sum=%lu limited=%lu music_samples=%lu music_clips=%lu\r\n",
             m->refills,m->total_ticks,m->first_max,m->full_max,
             m->late_blocks,m->samples,m->peak,m->abs_sum,m->limited,m->music_samples,m->music_clips);
}

static unsigned saved_music,saved_sfx;
bool game_idle(void) {
    return _g && _g->gameStarted && _g->gamestate==GS_DEMOSCREEN &&
           !_g->menuactive && !_g->advancedemo && !bench.active;
}
bool game_benchmark(bool low) {
    return game_idle() && game_benchmark_run(low,_g->snd_MusicVolume,_g->snd_SfxVolume,0);
}
bool game_benchmark_run(bool low,unsigned music,unsigned sfx,unsigned route) {
    if(!game_idle() || music>15 || sfx>15 || route>1) return false;
    memset(&bench,0,sizeof bench);
    bench.active=true;
    bench.route=route;
    saved_music=_g->snd_MusicVolume;
    saved_sfx=_g->snd_SfxVolume;
    bench.music=music;
    bench.sfx=sfx;
    S_SetMusicVolume(bench.music);
    S_SetSfxVolume(bench.sfx);
    bench.previous=low_detail;
    bench.detail=low_detail=low;
    G_DeferedInitNew(sk_medium,1,1);
    return true;
}
void game_sample_frame(uint32_t now) {
    if(!bench.active || bench.tics<35) return;
    if(bench.last_tic==bench.tics && !_g->menuactive) return;
    bench.last_tic=bench.tics;
    if(!bench.first_tic) {
        bench.first_tic=bench.tics;
#ifdef DOOM_GPU
        wad_bytes=wad_reads=wad_cycles=wad_hits=0;
        gpu_profile_start();
#endif
        bench.start=bench.last=now;
        bench.late=underruns;
    } else {
        unsigned dt=now-bench.last;
        bench.hist[dt<512?dt:512]++;
        if(dt>bench.max_ms) bench.max_ms=dt;
        bench.count++;
        bench.last=now;
        bench.elapsed=now-bench.start;
        bench.delays=underruns-bench.late;
    }
    if(bench.tics>=245 || _g->menuactive) {
#ifdef DOOM_GPU
        gpu_profile_stop();
#endif
        bench.active=false;
        low_detail=bench.previous;
        S_SetMusicVolume(saved_music);
        S_SetSfxVolume(saved_sfx);
        _g->menuactive=false;
        D_StartTitle();
    }
}
static unsigned percentile(unsigned pct) {
    unsigned sum=0;
    for(unsigned i=0;i<513;i++) {
        sum+=bench.hist[i];
        if(sum*100>=pct*bench.count) return i;
    }
    return 512;
}
void game_report(char *msg,unsigned len) {
    snprintf(msg,len,"bench=%u low=%u ticks=%u frames=%u ms=%lu p50=%u p95=%u p99=%u max=%u start=%u gap=%u lost=%u late=%lu sfx=%u music=%u map=%u title=%u current_music=%u current_sfx=%u\r\n",
        bench.active,bench.detail,bench.tics,bench.count,bench.elapsed,percentile(50),percentile(95),
        percentile(99),bench.max_ms,bench.first_tic,bench.max_samples,bench.lost,
        bench.delays,bench.sfx,bench.music,
        _g->gamemap,_g->gamestate==GS_DEMOSCREEN,_g->snd_MusicVolume,_g->snd_SfxVolume);
}

void game_new(void) {
    if(bench.active) { playing=false; return; }
    if(restoring) return;
    log_start();
    state=(checkpoint_t){1,_g->gameskill,_g->gametic,_g->basetic,0,0,0,0};
    playing=true;
    failed=false;
    run.count=0;
}
static void emit(void) {
    if(run.count && !log_push(&run,sizeof run)) failed=true;
    run.count=0;
}
void game_record(void) {
    if(restoring) return;
    ticks++;
    if(bench.active) {
        unsigned i=bench.tics++;
        ticcmd_t *cmd=&_g->netcmds[0][_g->gametic%BACKUPTICS];
        if(bench.route) *cmd=(ticcmd_t){.angleturn=i>70?128:0};
        else *cmd=(ticcmd_t){.forwardmove=i>=70 && i<160 ? 25 : 0,
                        .angleturn=i>=160 ? 640 : 0,.buttons=i>=80 ? BT_ATTACK : 0};
        return;
    }
    if(!playing||!_g->usergame||_g->demoplayback) { playing=false; return; }
    ticcmd_t *c=&_g->netcmds[0][_g->gametic%BACKUPTICS];
    run_t r={0,c->angleturn,c->forwardmove,c->sidemove,c->buttons,!!_g->menuactive};
    if(run.count==65535||memcmp((uint8_t*)&r+2,(uint8_t*)&run+2,6)) {
        emit();
        run=r;
    }
    run.count++;
    state.duration++;
}
static uint32_t digest(void) {
    player_t *p=&_g->players[0];
    if(!p->mo) return 0;
    int32_t v[]={_g->gamemap,_g->leveltime,_g->prndindex,p->health,p->armorpoints,
        p->mo->x,p->mo->y,p->mo->zr,p->mo->momx,p->mo->momy,p->readyweapon,
        p->killcount,p->itemcount,p->secretcount};
    return game_crc(game_crc(0,v,sizeof v),p->ammo,sizeof p->ammo);
}

static bool restore(void) {
    uint32_t size=log_open();
    checkpoint_t h;
    if(!size) return false;
    playing=false;
    unsigned bytes=size-sizeof h;
    if(bytes%sizeof run || !log_read(bytes,&h,sizeof h)||h.version!=1||h.skill>4||
        h.map<1||h.map>9||h.duration>35u*86400) return false;
    uint32_t total=0;
    run_t r;
    for(unsigned i=0;i<bytes;i+=sizeof r) {
        if(!log_read(i,&r,sizeof r)||!r.count||r.paused>1) return false;
        total+=r.count;
        watchdog_feed();
    }
    if(!total || total!=h.duration) return false;
    restoring=true;
    _g->menuactive=false;
    _g->advancedemo=false;
    _g->gametic=h.first_tick;
    _g->basetic=h.first_base;
    _g->gameaction=ga_nothing;
    G_ReloadDefaults();
    G_InitNew(h.skill,1,1);
    ST_Start();
    for(unsigned i=0;i<bytes;i+=sizeof r) {
        if(!log_read(i,&r,sizeof r)) game_fail("Save read error");
        _g->menuactive=r.paused;
        for(unsigned j=0;j<r.count;j++) {
            ticcmd_t *cmd=&_g->netcmds[0][_g->gametic%BACKUPTICS];
            *cmd=(ticcmd_t){.angleturn=r.turn,.forwardmove=r.forward,
                            .sidemove=r.side,.buttons=r.buttons};
            G_Ticker();
            _g->gametic++;
            watchdog_feed();
            if(!(_g->gametic&127)) game_service();
        }
    }
    _g->maketic=_g->gametic;
    _g->gamekeydown=0;
    _g->turnheld=h.turn & 0xffffff;
    game_move_phase=h.turn>>24;
    _g->menuactive=false;
    if(digest()!=h.digest) game_fail("Replay mismatch");
    state=h;
    run.count=0;
    failed=restoring=false;
    return playing=true;
}

void game_action(unsigned id) {
    if(id==1) { _g->alwaysRun=!_g->alwaysRun; dirty=true; }
    else if(id==4) dirty=true;
    else action=id;
}
void game_options(void) {
    if(!action && (!dirty||_g->menuactive)) return;
    unsigned request=action;
    action=0;
    bool sound=pwm_audio_is_running();
    if(sound) pwm_audio_stop();
    if(dirty) { game_prefs(false); dirty=false; }
    if(request==2) {
        bool ok=false;
        if(playing && _g->gamestate==GS_LEVEL && _g->players[0].mo && state.duration) {
            emit();
            state.digest=digest();
            state.map=_g->gamemap;
            state.turn=(_g->turnheld & 0xffffff) | ((uint32_t)game_move_phase<<24);
            ok=!failed && log_commit(&state);
            if(!ok) failed=true;
        }
        _g->players[0].message=ok?"GAME SAVED":"SAVE UNAVAILABLE";
    } else if(request==3) {
        lcd_clear(COLOR_BLACK);
        lcd_draw_string(14,86,"Restoring...",COLOR_WHITE,COLOR_BLACK);
        if(!restore()) _g->players[0].message="NO COMPATIBLE SAVE";
    }
    if(sound) pwm_audio_start(11025);
    game_reset_clock();
    _g->lastmadetic=game_time();
}
void game_lost_time(unsigned ms) {
    if(bench.active && bench.first_tic) bench.lost+=ms;
}
void game_audio(uint32_t samples) {
    static uint32_t prev;
    if(prev && samples>=prev && samples-prev>PWM_AUDIO_BUFFER_SIZE-128u) underruns++;
    if(bench.active && bench.first_tic && prev && samples>=prev && samples-prev>bench.max_samples)
        bench.max_samples=samples-prev;
    prev=samples;
}
