// Optional desktop playback. Produce exactly 80 samples for every game
// tick. The headless check uses this same mixer without opening WinMM.
#include "engine.h"
enum { CHUNK=80 };
static bool effects, running, single;
static uint8_t block[CHUNK];

static void sound_tick(unsigned gems,unsigned stock,float vy)
{
    if (!effects) return;
#ifdef GPU_RALLY
    (void)gems;(void)stock;(void)vy;
    if(mode==2 && !field.paused && !field.map && !field.driving){
        if(field.gunshot){engine_cue(SHOT);running=single=true;}
        else if(!single)running=false;
        field.gunshot=false;
    }else if(mode==2 && !field.paused && !field.map && field.driving){
        if(!running || single)engine_reset();
        engine_fill(&field.motor);
        running=true;single=false;
    }else
#endif
    if (mode==1 && (track.mode==RACING || track.mode==COUNTDOWN)) {
        if (!running || single) engine_reset();
        engine_fill(&track);
        running=true;
        single=false;
    }
#ifndef GPU_RALLY
    else if (mode==2 && !field.paused && field.ticks) {
        enum cue sound=NONE;
        if (field.found>gems) sound=field.done?COMPLETE_ISLE:BEACON;
        else if (stock!=field.blocks) sound=stock>field.blocks?BUILD:CHISEL;
        else if (field.vy>0 && vy<=0) sound=HOP;
        if (sound!=NONE) {
            engine_cue(sound);
            single=running=true;
        }
    }
#endif
    else running=false;
    for (unsigned i=0;i<CHUNK;i++) {
        if (running && single && engine_finished()) running=false;
        int v=running?engine_sample()-128:0;
        block[i]=(uint8_t)(128+v/3);
    }
}

#ifdef _WIN32
// No callback thread touches game state. WinMM owns each submitted
// buffer only until WHDR_DONE. A late render skips surplus audio.
#include <mmsystem.h>
enum { SLOTS=6 };
static HWAVEOUT player;
static WAVEHDR buffers[SLOTS];
static uint8_t queued[SLOTS][CHUNK];
static unsigned slot;

static void silence(void)
{
    if (player) waveOutReset(player);
    running=false;
    slot=0;
}

static void close_audio(void)
{
    effects=false;
    if (!player) return;
    silence();
    for (unsigned i=0;i<SLOTS;i++)
        if (buffers[i].dwFlags&WHDR_PREPARED)
            waveOutUnprepareHeader(player,&buffers[i],sizeof(WAVEHDR));
    waveOutClose(player);
    player=NULL;
}

static bool open_audio(void)
{
    WAVEFORMATEX fmt={WAVE_FORMAT_PCM,1,8000,8000,1,8,0};
    HWAVEOUT device=NULL;
    if (waveOutOpen(&device,WAVE_MAPPER,&fmt,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR) return false;
    player=device;
    memset(buffers,0,sizeof buffers);
    for (unsigned i=0;i<SLOTS;i++) {
        buffers[i].lpData=(LPSTR)queued[i];
        buffers[i].dwBufferLength=CHUNK;
        if (waveOutPrepareHeader(player,&buffers[i],sizeof(WAVEHDR))!=MMSYSERR_NOERROR) {
            close_audio();
            return false;
        }
    }
    effects=true;
    return true;
}

static void play_block(void)
{
    if (!player || (buffers[slot].dwFlags&WHDR_INQUEUE)) return;
    memcpy(queued[slot],block,CHUNK);
    if (waveOutWrite(player,&buffers[slot],sizeof(WAVEHDR))!=MMSYSERR_NOERROR) {
        close_audio();
        return;
    }
    slot=(slot+1)%SLOTS;
}
#endif
