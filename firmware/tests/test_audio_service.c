#include "audio_service.h"
#include "settings_store.h"
#include <assert.h>
#include <stdio.h>
instrument_options_t instrument_options = {255,3,false};
static unsigned pitch, volume;
void buzzer_pwm_off(void) { pitch=volume=0; }
void buzzer_pwm_set(uint32_t hz, uint32_t duty) { pitch=hz; volume=duty; }
#define tick(t,c,s) audio_service(t,c,2700,40,s)
int main(void)
{
    audio_cue(FX_ACCEPT,false);
    tick(UINT32_MAX-10,false,false);
    assert(pitch==1700 && volume==24);
    tick(10,false,false);
    assert(pitch>1700);
    tick(100,false,false);
    assert(!pitch);
    instrument_options.effects=0;
    audio_cue(FX_KEY,false);
    tick(101,false,false);
    assert(!pitch);
    audio_cue(FX_FUNCTION,true);
    tick(102,false,false);
    assert(pitch==1100);
    audio_cancel();
    tick(103,false,false);
    assert(!pitch);
    audio_usb(1000,30,500);
    audio_cue(FX_STOP,true);
    tick(104,false,false);
    assert(pitch==1000 && volume==30);
    tick(105,true,false);
    assert(pitch==2700 && volume==40);
    tick(106,false,false);
    assert(!pitch);
    audio_cue(FX_STOP,true);
    tick(107,false,true);
    tick(108,false,false);
    assert(!pitch);
    instrument_options.volume=0;
    audio_cue(FX_HOLD,true);
    tick(109,false,false);
    assert(!pitch);
    tick(110,true,false);
    assert(pitch==2700);
    audio_close();
    tick(111,true,false);
    assert(!pitch);
    puts("PASS effect gating, preview, USB, preemption, silence and shutdown");
}
